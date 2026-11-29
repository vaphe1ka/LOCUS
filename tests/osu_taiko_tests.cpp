#include "core/osu_taiko.h"
#include <iostream>
#include <stdexcept>

using namespace locus::core;
void Check(bool value) { if (!value) throw std::runtime_error("taiko conversion check failed"); }
int main() {
    const std::string header="osu file format v14\n[General]\nMode:1\n[Metadata]\nVersion:鬼\n";
    const std::string map=header+
        "[TimingPoints]\n100,600,4,2,0,100,1,0\n"
        "400,-50,4,2,0,100,0,0\n1900,400,4,2,0,100,1,0\n"
        "[HitObjects]\n0,0,100,1,0\n0,0,200,1,0\n0,0,250,1,0\n"
        "0,0,400,1,0\n0,0,700,2,0,L|1:1,1,100\n"
        "0,0,1000,8,0,1200\n0,0,1900,1,0\n0,0,2000,1,0\n"
        "0,0,2100,1,0\n0,0,2300,1,0\n";
    TaikoBeatmap source;
    std::string error;
    Check(ParseOsuTaiko(map,source,error));
    Check(source.title=="鬼" && source.notes.size()==10 && source.timing.size()==2);
    // 100 and 200 are triplet positions; 250 and 400 establish 150 ms
    // only when both endpoints are binary. Here 250 and 400 are binary.
    Check(source.timing[0].eighthMs==150 && source.timing[1].eighthMs==100);
    LoadedChart fast,slow;
    Check(ConvertOsuTaiko(source,TaikoGrid::Automatic,fast,error));
    Check(ConvertOsuTaiko(source,TaikoGrid::HalfSpeed,slow,error));
    const Heading expected[]={Heading::UpRight,Heading::UpRight,Heading::Left,
        Heading::DownRight,Heading::DownLeft,Heading::UpLeft,Heading::UpRight,
        Heading::Left,Heading::DownRight,Heading::DownLeft};
    for (std::size_t i=0;i<source.notes.size();++i) {
        Check(fast.route.turns[i].timeMs==source.notes[i]);
        Check(slow.route.turns[i].timeMs==source.notes[i]);
        Check(fast.route.turns[i].direction==expected[i]);
    }
    Check(slow.route.turns[2].direction==Heading::UpRight);
    Check(slow.route.turns[8].direction==Heading::Left);
    TaikoBeatmap sparse;
    Check(ParseOsuTaiko(header+"[TimingPoints]\n100,600,4,0,0,100,1,0\n"
        "[HitObjects]\n0,0,200,1,0\n0,0,300,1,0\n",sparse,error));
    Check(sparse.timing[0].eighthMs==300);
    Check(!ParseOsuTaiko(map+"0,0,2300,1,0\n",source,error));
    Check(source.notes.size()==10);
    auto wrong=map; wrong.replace(wrong.find("Mode:1"),6,"Mode:0");
    Check(!ParseOsuTaiko(wrong,source,error));
    std::cout<<"Taiko conversion checks passed\n";
}
