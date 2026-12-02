#pragma once

#include "app/audio_volume_fade.h"
#include "app/local_music.h"
#include "app/demo_transport.h"
#include "app/song_library.h"

#include <future>
#include "raylib.h"
#include <string>

namespace locus::app {

// Dedicated non-scored preview streams. Never seek or steal the active chart's
// music/clock; holding a Song Set selection starts audio at previewStartMs.
// Switching tracks fades OUT first, then fades IN the new source.
class MenuMusicPreview {
public:
    MenuMusicPreview()=default;
    explicit MenuMusicPreview(MusicOutputBackend& backend):song_(backend),staged_(backend) {}
    ~MenuMusicPreview() { Shutdown(); }
    bool Initialize(const core::Chart& demo);
    bool Select(const LibrarySong* song, const LibraryChart* difficulty,
                double now, std::string& error);
    void FadeOut(double now);
    void Update(double now, float masterVolume);
    void Pause(double now);
    void Resume(double now);
    void Shutdown();
    void ReleaseOutput(double now);
    bool RestoreOutput(double now);
    bool HasActiveMusic() const noexcept { return active_ != Source::None; }
    const std::string& Error() const noexcept { return error_; }
    std::shared_ptr<const Image> InstalledArtwork() const noexcept;

private:
    enum class Source { None, Demo, Song };
    struct PreviewKey {
        std::wstring localPath;
        std::string publication;
        bool operator==(const PreviewKey& other) const {
            return localPath==other.localPath&&publication==other.publication;
        }
        bool operator!=(const PreviewKey& other) const {return !(*this==other);}
        bool Empty() const {return localPath.empty()&&publication.empty();}
    };
    std::shared_ptr<const Image> activeArtwork_,stagedArtwork_;
    Source active_ = Source::None;
    Source pending_ = Source::None;
    LocalMusic song_;
    LocalMusic staged_;
    DemoTransport demo_;
    AudioVolumeFade envelope_;
    PreviewKey loadedKey_;
    PreviewKey pendingKey_;
    int activeStartMs_ = 0;
    int pendingStartMs_ = 0;
    bool switching_ = false;
    bool paused_ = false;
    double pausedAt_ = 0.0;
    bool outputSuspended_=false;
    double outputReleasedAt_=0.0;
    std::string error_;

    // Latest request is independent of the currently audible/fading stream.
    Source wanted_=Source::None;
    PreviewKey wantedKey_;
    int wantedStartMs_=0;
    double wantedAt_=0.0;
    struct ReadOutcome {
        std::shared_ptr<const EncodedMusicSource> source;
        std::wstring decoderPath;
        std::shared_ptr<const Image> artwork;
        std::string error;
    };
    std::future<ReadOutcome> reader_;
    PreviewKey readingKey_;
    std::shared_ptr<std::atomic<bool>> cancelRead_;
    void CancelRead() noexcept;
    void QueueSwitch(Source source,const PreviewKey& key,int startMs,double now);
    void DiscardFinishedRead();

    void ActivatePending(double now);
    void StopActive();
};
} // namespace locus::app
