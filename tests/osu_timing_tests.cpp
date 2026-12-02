#include "app/osu_timing.h"
#include <iostream>

int main() {
    locus::app::OsuTiming timing;
    std::string error;
    const auto input=
        "\xef\xbb\xbfosu file format v14\r\n"
        "[General]\r\nAudioFilename: song.ogg\r\nPreviewTime: 1250\r\n"
        "Mode: completely ignored\r\n"
        "[Events]\r\nthis does not describe any valid artwork\r\n"
        "[TimingPoints]\r\n2000,400,4,0,0,100,1,0\r\n"
        "-100,500,4,0,0,100,1,0\r\n0,-25,4,0,0,100,0,0\r\n"
        "2000,333.3333333333,4,0,0,100,1,0\r\n"
        "[HitObjects]\r\n\xff invalid objects are ignored entirely\r\n";
    if (!locus::app::ParseOsuTiming(input,timing,error) || timing.audioFile!="song.ogg" ||
        timing.previewMs!=1250 || timing.tempoMap.size()!=2 ||
        timing.tempoMap[0].timeMs!=-100 || timing.tempoMap[0].bpm!=120 ||
        timing.tempoMap[1].timeMs!=2000 || timing.tempoMap[1].bpm<179.99) {
        std::cerr<<"Timing data did not survive import: "<<error<<'\n';
        return 1;
    }
    if (locus::app::ParseOsuTiming("osu file format v14\n[General]\nAudioFilename: a.wav\n"
        "[TimingPoints]\n0,0\n",timing,error) || timing.audioFile!="song.ogg") {
        std::cerr<<"Failed import changed the accepted timing data.\n";
        return 1;
    }
}
