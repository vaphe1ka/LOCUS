#include "app/audio_output_monitor.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <atomic>
#include <mutex>
#include <new>
#include <system_error>
#include <thread>
#include <utility>

namespace locus::app {
namespace {
struct ReleaseCom {
    template<class T> void operator()(T* ptr) const noexcept {
        if(ptr) ptr->Release();
    }
};
template<class T> using ComPtr=std::unique_ptr<T,ReleaseCom>;
struct CloseEvent {
    void operator()(void* handle) const noexcept {
        if(handle) CloseHandle(handle);
    }
};
using Event=std::unique_ptr<void,CloseEvent>;

struct ComApartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~ComApartment() { if(SUCCEEDED(result)) CoUninitialize(); }
};

std::string Utf8(const wchar_t* text) {
    if(!text || !*text) return {};
    const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,
        text,-1,nullptr,0,nullptr,nullptr);
    if(size<=1) return {};
    std::string result(static_cast<std::size_t>(size),'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,
            text,-1,result.data(),size,nullptr,nullptr)) return {};
    result.pop_back();
    return result;
}

AudioOutputEndpoint ReadEndpoint(IMMDeviceEnumerator& enumerator) {
    IMMDevice* raw=nullptr;
    if(FAILED(enumerator.GetDefaultAudioEndpoint(eRender,eConsole,&raw)) || !raw)
        return {};
    ComPtr<IMMDevice> device(raw);
    LPWSTR rawId=nullptr;
    if(FAILED(device->GetId(&rawId)) || !rawId) return {};
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> id(rawId,CoTaskMemFree);
    auto utf8=Utf8(id.get());
    if(utf8.empty()) return {};
    AudioOutputEndpoint result{"windows:"+utf8,"Windows default output"};
    IPropertyStore* rawProperties=nullptr;
    if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&rawProperties)) && rawProperties) {
        ComPtr<IPropertyStore> properties(rawProperties);
        struct Property {
            PROPVARIANT value{};
            ~Property() { PropVariantClear(&value); }
        } property;
        if(SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName,&property.value)) &&
           property.value.vt==VT_LPWSTR) {
            auto name=Utf8(property.value.pwszVal);
            if(!name.empty()) result.name=std::move(name);
        }
    }
    return result;
}

// Core Audio callbacks never query a device, acquire a lock, or touch UI
// state. They only wake the COM-owning worker via a duplicated event handle.
class EndpointNotification final : public IMMNotificationClient {
public:
    explicit EndpointNotification(HANDLE event) noexcept {
        HANDLE duplicate=nullptr;
        if(DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&duplicate,
                           0,FALSE,DUPLICATE_SAME_ACCESS)) changed_.reset(duplicate);
    }
    bool Ready() const noexcept { return bool(changed_); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out) override {
        if(!out) return E_POINTER;
        *out=nullptr;
        if(iid==__uuidof(IUnknown) || iid==__uuidof(IMMNotificationClient)) {
            *out=static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining=--refs_;
        if(!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,ERole role,LPCWSTR) override {
        if(flow==eRender && role==eConsole) {
            defaultChanges_.fetch_add(1,std::memory_order_relaxed);
            Notify();
        }
        return S_OK;
    }
    std::uint64_t DefaultChanges() const noexcept {
        return defaultChanges_.load(std::memory_order_relaxed);
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR,DWORD) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,const PROPERTYKEY) override { return S_OK; }
private:
    void Notify() noexcept { if(changed_) SetEvent(changed_.get()); }
    std::atomic<ULONG> refs_{1};
    std::atomic<std::uint64_t> defaultChanges_{0};
    Event changed_;
};
} // namespace

struct AudioOutputMonitor::Impl {
    Event stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    Event changed{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    std::mutex mutex;
    std::optional<AudioOutputEndpoint> pending;
    std::atomic<bool> available{false};
    std::thread worker;

    Impl() {
        if(!stop || !changed) return;
        try { worker=std::thread([this]{ Run(); }); }
        catch(const std::system_error&) { /* Manual profiles remain available. */ }
    }
    ~Impl() {
        if(stop) SetEvent(stop.get());
        if(worker.joinable()) worker.join();
    }
    void Publish(AudioOutputEndpoint endpoint) {
        std::lock_guard<std::mutex> lock(mutex);
        pending=std::move(endpoint);
        available.store(true,std::memory_order_release);
    }
    std::optional<AudioOutputEndpoint> Take() {
        if(!available.load(std::memory_order_acquire)) return {};
        std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);
        if(!lock.owns_lock()) return {};
        auto result=std::move(pending);
        pending.reset();
        available.store(false,std::memory_order_release);
        return result;
    }
    void Run() noexcept {
        ComApartment apartment;
        if(FAILED(apartment.result)) return;
        IMMDeviceEnumerator* raw=nullptr;
        if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,
             __uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&raw))) || !raw) return;
        ComPtr<IMMDeviceEnumerator> enumerator(raw);
        ComPtr<EndpointNotification> notification(new(std::nothrow) EndpointNotification(changed.get()));
        const bool registered=notification && notification->Ready() &&
            SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(notification.get()));
        try {
            std::optional<AudioOutputEndpoint> previous;
            const HANDLE events[]{stop.get(),changed.get()};
            for(;;) {
                auto endpoint=ReadEndpoint(*enumerator);
                if (registered) endpoint.defaultChanges=notification->DefaultChanges();
                if(!previous || endpoint.id!=previous->id || endpoint.name!=previous->name ||
                    endpoint.defaultChanges!=previous->defaultChanges) {
                    previous=endpoint;
                    Publish(std::move(endpoint));
                }
                // Native endpoint notifications are the normal path. Only
                // if registration fails do we poll, still off the UI thread.
                const DWORD result=WaitForMultipleObjects(2,events,FALSE,
                    registered ? INFINITE : 750);
                if(result!=WAIT_OBJECT_0+1 && result!=WAIT_TIMEOUT) break;
            }
        } catch(...) { /* Optional endpoint detection must not kill audio. */ }
        if(registered) enumerator->UnregisterEndpointNotificationCallback(notification.get());
    }
};

AudioOutputMonitor::AudioOutputMonitor():impl_(std::make_unique<Impl>()) {}
AudioOutputMonitor::~AudioOutputMonitor()=default;
std::optional<AudioOutputEndpoint> AudioOutputMonitor::TakeChange() {
    return impl_->Take();
}
} // namespace locus::app

#else
namespace locus::app {
struct AudioOutputMonitor::Impl {};
AudioOutputMonitor::AudioOutputMonitor()=default;
AudioOutputMonitor::~AudioOutputMonitor()=default;
std::optional<AudioOutputEndpoint> AudioOutputMonitor::TakeChange() { return {}; }
} // namespace locus::app
#endif
