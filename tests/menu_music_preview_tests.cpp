#include "app/menu_music_preview.h"
#include "core/demo_audio.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
using namespace locus::app;
class Stream final:public MusicOutputStream {
public:
    double DurationSeconds() const override { return 16.0; }
    double PlayedSeconds() const override { return 0.0; }
    bool Playing() const override { return playing; }
    void SetVolume(float) override {}
    void SetPitch(float) override {}
    void Play() override { playing=true; }
    void Seek(float) override {}
    void Pause() override { playing=false; }
    void Resume() override { playing=true; }
    void Stop() override { playing=false; }
    void Update() override {}
    bool playing=false;
};
class Backend final:public MusicOutputBackend {
public:
    bool available=true;
    bool Ready() const override { return available; }
    bool SupportsPitchPreserving() const noexcept override { return false; }
    bool HasConsumedAudioCursor() const noexcept override { return false; }
    std::unique_ptr<MusicOutputStream> Open(const char*,const std::uint8_t*,int count) override {
        ownerOnly &= std::this_thread::get_id()==owner;
        ++opens;
        return count>44?std::make_unique<Stream>():nullptr;
    }
    std::thread::id owner=std::this_thread::get_id();
    bool ownerOnly=true;
    int opens=0;
};
}
int main() {
    using namespace locus::app;
    namespace fs=std::filesystem;
    bool ok=true;
    const auto check=[&](bool pass,const char* message) {
        if (!pass) std::cerr<<"MENU_PREVIEW_FAIL "<<message<<'\n';
        ok &= pass;
    };
    const auto folder=fs::temp_directory_path()/("locus-menu-preview-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    const auto wav=locus::core::MakeDemoClickWav(120.0,4);
    LibrarySong a,b,c;
    a.audioFile=folder/"a.wav"; b.audioFile=folder/"b.wav"; c.audioFile=folder/"missing.wav";
    for (const auto& path:{a.audioFile,b.audioFile}) {
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(wav.data()),static_cast<std::streamsize>(wav.size()));
        check(out.good(),"fixture audio");
    }
    Backend backend;
    MenuMusicPreview preview(backend);
    std::string error;
    preview.Select(&a,nullptr,0.0,error);
    preview.Select(&a,nullptr,0.07,error); // Start a read, not a decoder.
    check(backend.opens==0,"selection does not synchronously open decoder");
    preview.Select(&b,nullptr,0.08,error);
    double now=0.15;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while (!preview.HasActiveMusic() && std::chrono::steady_clock::now()<deadline) {
        preview.Select(&b,nullptr,now,error);
        preview.Update(now,1.0f);
        now+=0.01;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(preview.HasActiveMusic() && backend.opens==1 && backend.ownerOnly,
          "only latest audio reaches owner-thread decoder");
    preview.Pause(now);
    preview.Update(now+2.0,1.0f);
    check(preview.HasActiveMusic() && backend.opens==1,
          "gameplay suspension retains the menu decoder");
    preview.Resume(now+3.0);
    now+=3.0;
    check(preview.Select(&b,nullptr,now,error) && backend.opens==1,
          "return to menu resumes selected source without reopening");
    preview.Select(&c,nullptr,now,error);
    preview.Select(&c,nullptr,now+0.07,error);
    const auto failDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while (error.empty() && std::chrono::steady_clock::now()<failDeadline) {
        preview.Select(&c,nullptr,now+0.08,error);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(!error.empty() && preview.HasActiveMusic() && backend.opens==1,
          "failed replacement preserves active preview");
    // A disconnected device releases the old stream, but the cached
    // audio stays usable across multiple reconnects, including failure.
    preview.ReleaseOutput(now+0.09);
    backend.available=false;
    check(!preview.RestoreOutput(now+1.0) && preview.HasActiveMusic() && backend.opens==1,
          "failed device reopen retains active preview source");
    backend.available=true;
    fs::remove(b.audioFile); // recovery must not depend on reading disk
    check(preview.RestoreOutput(now+2.0) && preview.HasActiveMusic() && backend.opens==2,
          "reconnection resumes cached preview after source disappears");
    preview.ReleaseOutput(now+3.0);
    check(preview.RestoreOutput(now+4.0) && backend.opens==3 && backend.ownerOnly,
          "second device reconnection uses the same owner");
    now+=4.0;
    preview.Pause(now);
    preview.FadeOut(now+0.1);
    preview.Update(now+0.5,1.0f);
    check(!preview.HasActiveMusic(),"leaving menu retires stream");
    preview.Shutdown();
    std::error_code ec;
    fs::remove_all(folder,ec);
    return ok?0:1;
}
