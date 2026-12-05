#include "app/local_identity.h"
#include "app/chart_playability.h"
#include "app/song_library.h"
#include "core/chart_editor.h"
#include "core/timed_route.h"
#include "core/score_verification.h"
#include "song_fixture.h"
#include <miniz.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
using namespace locus::app;

void Check(bool ok,const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
struct Temp {
    fs::path path=fs::temp_directory_path()/("locus-osu-timing-"+NewLocalId());
    Temp() { fs::create_directory(path); }
    ~Temp() { std::error_code ec; fs::remove_all(path,ec); }
};
std::string Map(int bpmBeatMs,int offsetMs,int preview) {
    return "osu file format v14\n[General]\nAudioFilename: song.wav\nMode: 3\nPreviewTime: "+
        std::to_string(preview)+"\n[Metadata]\nTitle: Source metadata ignored\n"
        "[Events]\n0,0,missing.png\n[TimingPoints]\n"+std::to_string(offsetMs)+","+
        std::to_string(bpmBeatMs)+",4,0,0,100,1,0\n2000,400,4,0,0,100,1,0\n"
        "[HitObjects]\nThis is not a valid source gameplay object\n";
}
void Drafts(const SongLibrary& library,int count) {
    Check(library.ChartCount()==count,"wrong number of native drafts");
    for (const auto& set:library.Songs()) {
        Check(set.title!="Source metadata ignored" && set.backgroundImage.empty() &&
            set.tempoMap.size()==2 && set.tempoMap[1].bpm==150 &&
            fs::is_regular_file(set.audioFile),"only audio and timing belong to the imported set");
        locus::core::LoadedChart chart;
        std::string error;
        Check(set.charts.size()==1 && set.charts.front().CopyPayload(chart,error),error);
        Check(chart.title=="Draft" && chart.route.turns.empty() &&
            chart.route.tempoMap==set.tempoMap,"source objects must never reach the native draft");
    }
}
}

int main(int argc,char** argv) {
    Temp temp;
    if (argc==2 || argc==3) {
        SongLibrary gameLibrary(temp.path/"Songs");
        fs::path installed;
        std::string error;
        Check(gameLibrary.ImportPackage(fs::u8path(argv[1]),installed,error),error);
        Check(gameLibrary.ChartCount()>0,"converted pack did not install any difficulty");
        if (argc==3) Check(gameLibrary.ChartCount()==1,"replay fixture needs exactly one difficulty");
        for (const auto& set:gameLibrary.Songs()) for (const auto& difficulty:set.charts) {
            locus::core::LoadedChart chart;
            Check(difficulty.CopyPayload(chart,error),error);
            Check(!chart.route.turns.empty(),"converted chart lost its turns");
            Check(ValidatePlayableRoute(chart.route,error),error);
            Check(locus::core::PrepareChartForSong(chart,4.0,error),error);
            locus::core::TimedRoute route;
            Check(route.Compile(chart.route,chart.offsetSeconds),"cannot prepare imported route for play");
            locus::core::ChartEditor editor;
            editor.SetRejectReversals(true);
            editor.Load(chart);
            Check(editor.SetSongDuration(4.0) && editor.SelectTurnAtTimeMs(chart.route.turns.front().timeMs),
                  "cannot open converted route for editing");
            if (argc==3) {
                using namespace locus::core;
                ReplayTrace trace;
                trace.judgementVersion=kJudgementRulesVersion;
                trace.offsetSeconds=chart.offsetSeconds;
                for (const auto& event:chart.route.turns) {
                    const unsigned keys=HeadingArrowMask(event.direction);
                    for (unsigned key=0;key<4;++key)
                        if (keys & (1u<<key))
                            trace.events.push_back({static_cast<ReplayAction>(key),event.timeMs/1000.0});
                }
                const auto score=EvaluateOnlineReplay(chart.route,chart.offsetSeconds,trace,{4000,100,0,0});
                Check(score && score->grades.perfect==trace.events.size(),"client scored a non-perfect fixture replay");
                std::string bytes;
                Check(EncodeReplay(trace,bytes),"cannot encode fixture replay");
                std::ofstream out(fs::u8path(argv[2]),std::ios::binary);
                out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
                out.close();
                Check(out.good(),"cannot write fixture replay");
                std::cout<<score->grades.perfect<<'\n';
            }
        }
        return 0;
    }
    const auto wav=temp.path/"song.wav";
    Check(locus::test::WriteSilentWav(wav),"WAV fixture");
    const auto loose=temp.path/"source.osu";
    { std::ofstream out(loose); out<<Map(500,-50,125); }
    SongLibrary library(temp.path/"Songs");
    std::atomic<bool> cancel{true};
    const auto cancelled=library.ImportOsuTiming(loose,&cancel);
    Check(!cancelled.files.empty() && !cancelled.files.front().indexed,"cancelled loose map was indexed");
    auto batch=library.ImportOsuTiming(loose);
    Check(batch.files.size()==1 && batch.files.front().indexed,batch.files.front().error);
    Drafts(library,1);
    Check(library.Songs().front().previewStartMs==125,"preview did not survive");

    std::ifstream in(wav,std::ios::binary);
    const std::string audio{std::istreambuf_iterator<char>(in),{}};
    const auto osz=temp.path/"source.osz";
    mz_zip_archive zip{};
    Check(mz_zip_writer_init_file(&zip,osz.string().c_str(),0)!=0,"open archive fixture");
    const auto add=[&](const char* name,const std::string& content) {
        Check(mz_zip_writer_add_mem(&zip,name,content.data(),content.size(),MZ_BEST_COMPRESSION)!=0,"add archive entry");
    };
    add("a.osu",Map(500,-50,125));
    add("b.osu",Map(500,-50,125));
    add("c.osu",Map(600,150,500));
    add("song.wav",audio);
    Check(mz_zip_writer_finalize_archive(&zip) && mz_zip_writer_end(&zip),"save archive fixture");
    const auto archive=library.ImportOsuTiming(osz);
    Check(archive.files.size()==2 && archive.files[0].indexed && archive.files[1].indexed,
        "distinct OSZ timelines create separate empty drafts");
    Drafts(library,3);
    std::cout<<"OSU and OSZ timing import checks passed\n";
}
