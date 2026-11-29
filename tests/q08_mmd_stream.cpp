#include "pm2/audio.hpp"
#include "pm2/mmd_player.hpp"
#include "pm2/pc98_tick_scheduler.hpp"
#include "pm2/resource_provider.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <utility>

namespace {
void require(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}
void parserBoundaries() {
    // Legacy header with no user-SysEx pointer; actual FE is one byte.
    std::vector<std::uint8_t> data(0x4a, 0);
    data[0] = 120; data[2] = 0x4a;
    data.insert(data.end(), {60, 48, 24, 100, 0xfe});
    std::string error;
    const auto song = pm2::parseMmdSong(data, &error);
    require(song && song->events.size() == 2 && song->lengthTicks == 48,
            "one-byte final FE: " + error);
    // Missing FE must not consume the following track's terminator.
    data[6] = 0x4e; data[9] = 1;
    require(!pm2::parseMmdSong(data, &error), "missing FE crossed track boundary");
}
void replacementGate() {
    std::vector<std::uint8_t> data(0x4a, 0);
    data[0]=120; data[2]=0x4a;
    // Original pitch is still sounding at tick 12. A shorter gate replaces
    // the old tick-100 release with tick 20, not max(100,20).
    data.insert(data.end(), {60,12,100,90,60,8,8,90,60,4,4,90,0xfe});
    std::string error;
    const auto song=pm2::parseMmdSong(data,&error);
    require(song && song->events.size()==4 && song->lengthTicks==24,
            "replacement gate and recomputed end: "+error);
    const auto& e=song->events;
    require(e[0].tick==0 && e[0].status==0x90 && e[0].data2==90 &&
            e[1].tick==20 && e[1].status==0x90 && e[1].data2==0 &&
            e[2].tick==20 && e[2].status==0x90 && e[2].data2==90 &&
            e[3].tick==24 && e[3].status==0x90 && e[3].data2==0,
            "9n zero release before same-tick retrigger");
    // A longer replacement remains a tie, not a retrigger.
    data.resize(0x4a);
    data.insert(data.end(), {60,12,16,90,60,32,32,90,0xfe});
    const auto extended=pm2::parseMmdSong(data,&error);
    require(extended && extended->events.size()==2 &&
            extended->events.back().tick==44 && extended->lengthTicks==44,
            "longer replacement gate");
}
void residentGateOrder() {
    std::vector<std::uint8_t> data(0x4a, 0);
    data[0]=120; data[2]=0x4a;
    // Two notes occupy slots 15 then 14. Tick 12 executes the CC first,
    // releases both in slot order (61,60), then advances the track.
    data.insert(data.end(), {60,0,12,90,61,12,12,90,0xeb,1,7,80,0xfe});
    std::string error;
    auto song=pm2::parseMmdSong(data,&error);
    require(song && song->events.size()==5, "resident slot order: "+error);
    const auto& e=song->events;
    require(e[2].status==0xb0 && e[2].tick==12 && e[3].data1==61 &&
            e[3].data2==0 && e[4].data1==60 && e[4].data2==0,
            "CC before natural release in ascending slot order");
    // A same-pitch retrigger is immediate, unlike ordinary expiry.
    data.resize(0x4a);
    data.insert(data.end(), {60,0,12,90,61,12,12,90,60,12,12,90,0xfe});
    song=pm2::parseMmdSong(data,&error);
    require(song && song->events.size()==6 && song->events[2].data1==60 &&
            song->events[2].data2==0 && song->events[3].data1==60 &&
            song->events[3].data2==90 && song->events[4].data1==61,
            "same-pitch immediate release before retrigger, other release after");
    // E6 changes channel after releasing gates, including E6=0 -> channel 15.
    data.resize(0x4a);
    data.insert(data.end(), {60,4,12,90,0xe6,0,0,0,61,4,4,90,0xfe});
    song=pm2::parseMmdSong(data,&error);
    require(song && song->events.size()==5 && song->events[1].tick==4 &&
            song->events[1].status==0x90 && song->events[1].data2==0 &&
            song->events[2].kind==pm2::MmdEventKind::ChannelChange &&
            song->events[3].status==0x9f, "E6 release and channel wrap");
    // FF is a four-byte step, not a physical FE terminator.
    data.resize(0x4a);
    data.insert(data.end(), {0xff,4,0,0,60,4,4,90,0xfe});
    song=pm2::parseMmdSong(data,&error);
    require(song && song->events[0].tick==4, "FF normal step");
    // P31/G31: NP2 integer half-BPM relative tempo, 144 * 45 / 64 -> 101.
    pm2::MmdSong tempo;
    tempo.tempoBpm=144; tempo.lengthTicks=48;
    pm2::MmdEvent change; change.kind=pm2::MmdEventKind::Tempo;
    change.tempoMultiplier=45; tempo.events.push_back(change);
    auto timeline=pm2::buildMmdRenderTimeline(tempo,44100,10,&error);
    require(timeline && timeline->tickFrames[48]==26198, "NP2 half BPM clock");
}
void sysexSlotBoundaries() {
    // Header extension points to 8 offsets, followed by two templates.
    // The first slot's F7 must not be borrowed from the second.
    std::vector<std::uint8_t> data(0x4c, 0);
    data[0]=120; data[2]=0x4c; data[0x4a]=0x51;
    data.insert(data.end(), {0x90, 0, 0, 100, 0xfe});
    data.resize(0x61, 0);
    data[0x51]=0x61; data[0x53]=0x6c;
    data.insert(data.end(), {0x41,0x10,0x16,0x12,0x83,0x10,0,0x16,0x81,0x84,0xf7,0xf7});
    std::string error;
    auto song=pm2::parseMmdSong(data,&error);
    require(song && song->events.size()==1 &&
            song->events.front().sysex==std::vector<std::uint8_t>{0xf0,0x41,0x10,0x16,0x12,0x10,0,0x16,100,0x76,0xf7},
            "INITMT Roland checksum expansion: "+error);
    data[0x4c]=0x91;
    song=pm2::parseMmdSong(data,&error);
    require(song && song->events.empty(), "empty User SysEx is a no-op");
    data[0x4c]=0x90;
    data[0x6b]=0x01;
    require(!pm2::parseMmdSong(data,&error), "User SysEx crossed slot boundary");
    data[0x6b]=0xf7; data[0x51]=0x50;
    require(!pm2::parseMmdSong(data,&error), "User SysEx accepted pointer into track data");
}
void cursorLoop() {
    pm2::MmdSong song;
    song.events.resize(3);
    for (std::uint32_t i=0; i<3; ++i) song.events[i].order=i;
    pm2::MmdRenderTimeline timeline{{0,2,4},5,2,5};
    pm2::MmdPlaybackCursor cursor(std::move(song),std::move(timeline));
    std::vector<std::uint32_t> events;
    std::vector<std::int16_t> output(18);
    std::size_t produced=0;
    std::string error;
    auto dispatch=[&](const pm2::MmdEvent& event, std::string&) {
        events.push_back(event.order); return true;
    };
    int synthFrame=0;
    auto write=[&](std::span<std::int16_t> dest,std::string&) {
        for (std::size_t i=0;i<dest.size();i+=2) {
            dest[i]=dest[i+1]=static_cast<std::int16_t>(++synthFrame);
        }
        return true;
    };
    require(cursor.render(std::span<std::int16_t>(output).first(6),produced,dispatch,write,error)
            && produced==3,"first chunk: "+error);
    require(cursor.render(std::span<std::int16_t>(output).subspan(6),produced,dispatch,write,error)
            && produced==6,"second chunk: "+error);
    require(events==std::vector<std::uint32_t>{0,1,2,1,2,1},"loop event replay order");
    require(output[0]==1 && output[16]==9,"synth state restarted at loop");
    pm2::MmdSong finite;
    pm2::MmdPlaybackCursor finiteCursor(std::move(finite),{{},2,0,0});
    require(finiteCursor.render(output,produced,dispatch,write,error) && produced==2,"finite EOF");
    require(finiteCursor.render(output,produced,dispatch,write,error) && produced==0,"finite repeated EOF");
}
void cursorStop() {
    pm2::MmdSong song;
    for (const auto& m : std::array<std::array<std::uint8_t,3>,4>{{
            {0x92,60,90},{0x93,61,90},{0x92,60,0},{0x92,62,90}}}) {
        pm2::MmdEvent e;
        e.status=m[0]; e.data1=m[1]; e.data2=m[2];
        song.events.push_back(e);
    }
    pm2::MmdPlaybackCursor cursor(std::move(song),{{0,1,2,3},10,0,0});
    std::array<std::int16_t,8> out{};
    std::size_t produced=0;
    std::string error;
    auto write=[](std::span<std::int16_t>, std::string&) { return true; };
    auto ignore=[](const pm2::MmdEvent&, std::string&) { return true; };
    require(cursor.render(out,produced,ignore,write,error) && produced==4,
            "render before stop");
    std::vector<std::array<std::uint8_t,3>> releases;
    auto release=[&](const pm2::MmdEvent& e,std::string&) {
        releases.push_back({e.status,e.data1,e.data2}); return true;
    };
    require(cursor.releaseNotes(release,error) &&
            releases==std::vector<std::array<std::uint8_t,3>>{{0x92,62,0},{0x93,61,0}},
            "STOP releases only active notes");
    require(cursor.releaseNotes(release,error) && releases.size()==2,
            "STOP is idempotent");
}
void resident22gRules() {
    std::vector<std::uint8_t> data(0x4a, 0);
    data[0]=120; data[2]=0x4a;
    data.insert(data.end(), {0xf9,0,0,0,60,2,1,90,0xf8,127,0,0,0xfe});
    std::string error;
    auto finite=pm2::parseMmdSong(data,&error);
    require(finite && !finite->loops() && finite->lengthTicks==254 && finite->events.size()==254,
            "F8 127 is finite: "+error);
    data.resize(0x4a);
    data.insert(data.end(), {60,2,48,90,0xfe});
    finite=pm2::parseMmdSong(data,&error);
    require(finite && finite->lengthTicks==2 && finite->events.back().tick==2,
            "FE stops occupied gates");
    data.resize(0x4a);
    data.insert(data.end(), {60,0,48,90,0xfe});
    finite=pm2::parseMmdSong(data,&error);
    require(finite && finite->events.size()==2 && finite->events[0].data2==90 &&
            finite->events[1].data2==0, "FE same tick release follows Note On");
    pm2::MmdSong song;
    song.tempoBpm=120; song.lengthTicks=400;
    song.fadeTracks[0]={2,400,false};
    pm2::MmdEvent volume; volume.status=0xb2; volume.data1=7; volume.data2=100;
    song.events.push_back(volume); volume.tick=8; volume.data2=80;
    song.events.push_back(volume);
    pm2::MmdRenderTimeline timeline{{0,8},401,0,0};
    for (std::uint32_t i=0;i<=400;++i) timeline.tickFrames.push_back(i);
    pm2::MmdPlaybackCursor cursor(std::move(song),std::move(timeline));
    cursor.beginFade();
    std::vector<std::array<unsigned,2>> values;
    auto dispatch=[&](const pm2::MmdEvent& e,std::string&) {
        if (e.status==0xb2 && e.data1==7) values.push_back({static_cast<unsigned>(e.tick),e.data2});
        return true;
    };
    auto write=[](std::span<std::int16_t>,std::string&) {return true;};
    std::vector<std::int16_t> pcm(800);
    std::size_t produced=0;
    require(cursor.render(pcm,produced,dispatch,write,error) && produced==343,"fade high-bit completion");
    require(values.size()==44 && values[0]==std::array<unsigned,2>{0,100} &&
            values[1]==std::array<unsigned,2>{7,97} && values[2]==std::array<unsigned,2>{8,77} &&
            values[3]==std::array<unsigned,2>{15,74} && values.back()[1]==0,
            "raw CC7 retained and attenuated on musical ticks");
    require(cursor.render(pcm,produced,dispatch,write,error) && produced==0,"completed fade EOF");
    std::vector<std::array<unsigned,3>> reset;
    require(pm2::MmdPlaybackCursor::resetChannelControllers([&](const pm2::MmdEvent& e,std::string&) {
        reset.push_back({e.status,e.data1,e.data2});return true;},error) && reset.size()==80 &&
        reset[0]==std::array<unsigned,3>{0xe0,0,64} && reset[3]==std::array<unsigned,3>{0xb0,7,127} &&
        reset.back()==std::array<unsigned,3>{0xbf,10,64}, "mstart controller reset");
}
void timerWord() {
    pm2::Pc98TickScheduler scheduler;
    scheduler.setCounter(0,0xffffU);
    (void)scheduler.advance();
    require(scheduler.counter(0)==0xfffeU,"timer lost unsigned WORD range");
    (void)scheduler.advance();
    require(scheduler.counter(0)==0xfffdU,"live WORD timer did not continue");
}
void retailCorpus(const char* root) {
    const auto provider=pm2::ResourceProvider::open(root);
    std::vector<std::string> names{"INITMT.MMD","INITGM.MMD"};
    for(int mode=0;mode<2;++mode) {
        for(int n=1;n<=31;++n) names.push_back(pm2::numberedMusicResource(n,mode));
        for(int n=1001;n<=1007;++n) names.push_back(pm2::numberedMusicResource(n,mode));
    }
    for(const auto& name:names) {
        std::string error;
        const auto bytes=provider.read(name);
        const auto song=pm2::parseMmdSong(bytes,&error);
        require(song && !song->events.empty(),name+": "+error);
        require(bool(pm2::buildMmdRenderTimeline(*song,44100,600,&error)),name+": "+error);
    }
    std::cout << names.size() << " retail MMD parser/timeline cases\n";
}
}
int main(int argc,char** argv) {
    try {
        parserBoundaries(); replacementGate(); residentGateOrder(); sysexSlotBoundaries(); cursorLoop(); cursorStop(); resident22gRules(); timerWord();
        if(argc==2) retailCorpus(argv[1]);
        std::cout << "PASS MMD parser/cursor and WORD timer\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n'; return 1;
    }
}
