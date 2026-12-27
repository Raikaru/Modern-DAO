// Run unchanged against the game's original Win32 libraries and then on x64.
// Use local interface effects and optionally the English voice bank.
// Never export decoded audio or bank data.
#include "wire.h"
#include "video.h"
#include <fmod_event.hpp>
#include <atomic>
#include <cmath>
#include <fstream>

using wire::Check;
namespace
{
std::string root, voice;
std::atomic<unsigned> opens{}, closes{}, reads{}, seeks{}, bytes{}, selections{};
char cookie;
FMOD_RESULT F_CALLBACK Open(const char *name, int unicode, unsigned *n, void **handle, void **user)
{
    if (!name || unicode || !handle || !n || !user) return FMOD_ERR_INVALID_PARAM;
    std::string leaf(name);
    auto start = leaf.find_last_of("/\\");
    if (start != std::string::npos) leaf.erase(0, start + 1);
    if (leaf.empty() || leaf.find(':') != std::string::npos || leaf.find("..") != std::string::npos)
        return FMOD_ERR_FILE_NOTFOUND;
    FILE *file = fopen((root + "/" + leaf).c_str(), "rb");
    if (!file && !voice.empty()) file = fopen((voice + "/" + leaf).c_str(), "rb");
    if (!file) { fprintf(stderr, "Missing bank %s\n",leaf.c_str()); return FMOD_ERR_FILE_NOTFOUND; }
    fseek(file,0,SEEK_END);
    *n = unsigned(ftell(file));
    rewind(file);
    *handle = file; *user = &cookie;
    ++opens;
    return FMOD_OK;
}
FMOD_RESULT F_CALLBACK Close(void *file, void *user)
{
    if (user != &cookie) return FMOD_ERR_INVALID_PARAM;
    ++closes;
    return fclose(static_cast<FILE *>(file)) ? FMOD_ERR_FILE_BAD : FMOD_OK;
}
FMOD_RESULT F_CALLBACK Read(void *file, void *buf, unsigned length, unsigned *n, void *user)
{
    if (user != &cookie) return FMOD_ERR_INVALID_PARAM;
    ++reads;
    *n = unsigned(fread(buf,1,length,static_cast<FILE *>(file)));
    bytes += *n;
    return *n < length ? FMOD_ERR_FILE_EOF : FMOD_OK;
}
FMOD_RESULT F_CALLBACK Seek(void *file, unsigned position, void *user)
{
    if (user != &cookie) return FMOD_ERR_INVALID_PARAM;
    ++seeks;
    return fseek(static_cast<FILE *>(file),long(position),SEEK_SET) ? FMOD_ERR_FILE_COULDNOTSEEK : FMOD_OK;
}
FMOD_RESULT F_CALLBACK Select(FMOD_EVENT *, FMOD_EVENT_CALLBACKTYPE type, void *, void *param2, void *user)
{
    if (user != &cookie) return FMOD_ERR_INVALID_PARAM;
    if (type == FMOD_EVENT_CALLBACKTYPE_SOUNDDEF_SELECTINDEX && param2) {
        ++selections;
        *static_cast<int *>(param2) = 0;
    }
    return FMOD_OK;
}
void Expect(FMOD_RESULT r, const char *where)
{
    if (r != FMOD_OK) throw std::runtime_error(std::string(where) + " FMOD result " + std::to_string(r));
}
#define AUDIO(call) Expect((call), #call)

// Test the game-specific ProgrammerSelected speech callback. Choose one
// entry from a local voice bank, without keeping any audio or dialogue text.
void TestSpeech(FMOD::EventSystem *events, FILE *csv)
{
    using namespace FMOD;
    EventProject *project = nullptr;
    AUDIO(events->load("bed100cr_tamlen.fev",nullptr,&project));
    int n = 0;
    AUDIO(project->getNumEvents(&n));
    Check(n > 0,"No speech events");
    int selected = -1;
    for (int i=0; i<n; ++i) {
        Event *info = nullptr;
        AUDIO(project->getEventByProjectID(i,FMOD_EVENT_INFOONLY,&info));
        char *name = nullptr;
        FMOD_EVENT_INFO data{};
        AUDIO(info->getInfo(nullptr,&name,&data));
        FMOD_MODE mode = 0;
        AUDIO(info->getPropertyByIndex(FMOD_EVENTPROPERTY_MODE,&mode,false));
        fprintf(csv,"speech,%d,%s,%d\n",i,name,data.lengthms);
        if (name && !strcmp(name,"VOambient") && (mode & FMOD_3D)) selected = i;
    }
    Check(selected >= 0,"Missing 3D VOambient event");
    Event *line = nullptr;
    AUDIO(project->getEventByProjectID(selected,FMOD_EVENT_DEFAULT,&line));
    char *lines = nullptr;
    AUDIO(line->getProperty("all_lines_list",&lines,true));
    Check(lines && *lines,"Missing dialogue line IDs");
    fprintf(csv,"property,%d,all_lines_list,%zu\n",selected,strlen(lines));
    EventParameter *distance = nullptr;
    AUDIO(line->getParameterByIndex(0,&distance));
    int index = 0;
    char *parameter = nullptr;
    AUDIO(distance->getInfo(&index,&parameter));
    EventParameter *found = nullptr;
    AUDIO(line->getParameter(parameter,&found));
    Check(found == distance,"Parameter identity changed");
    float lo = 0, hi = 0;
    AUDIO(distance->getRange(&lo,&hi));
    Check(hi > lo,"Invalid distance parameter");
    float current = 0;
    AUDIO(distance->getValue(&current));
    Check(std::isfinite(current),"Invalid parameter value");
    fprintf(csv,"parameter,%d,%s,%g\n",index,parameter,hi-lo);
    FMOD_VECTOR pos{0,0,1}, velocity{}, direction{0,0,-1};
    AUDIO(line->set3DAttributes(&pos,&velocity,&direction));
    AUDIO(line->set3DOcclusion(0.2f,0.25f));
    unsigned before = selections;
    AUDIO(line->setCallback(Select,&cookie));
    AUDIO(line->start());
    bool active = false;
    for (int frame=0; frame<200; ++frame) {
        AUDIO(events->update());
        FMOD_EVENT_STATE state = 0;
        AUDIO(line->getState(&state));
        if ((state & FMOD_EVENT_STATE_PLAYING) && (state & FMOD_EVENT_STATE_CHANNELSACTIVE)) {
            active = true;
            break;
        }
        Sleep(10);
    }
    unsigned callbacks = selections - before;
    fprintf(stderr,"3D speech active %d, selection callbacks %u\n",int(active),callbacks);
    Check(active && callbacks > 0,"Speech callback or active channel missing");
    fprintf(csv,"selection,%d,VOambient,%u\n",selected,callbacks);
    pos.z = 3.f;
    AUDIO(line->set3DAttributes(&pos,&velocity,&direction));
    AUDIO(events->update());
    AUDIO(distance->getValue(&current));
    Check(std::abs(current - 3.f) < 0.001f,"3D event did not move");
    fprintf(csv,"distance,%d,after_move,%g\n",selected,current);
    AUDIO(line->stop(true));
    AUDIO(project->release());
}


void Test(FILE *csv, const char *movies)
{
    using namespace FMOD;
    EventSystem *events = nullptr;
    System *system = nullptr;
    AUDIO(FMOD_Memory_Initialize(nullptr,0,nullptr,nullptr,nullptr,FMOD_MEMORY_XBOX360_PHYSICAL));
    AUDIO(EventSystem_Create(&events));
    AUDIO(events->getSystemObject(&system));
    unsigned version = 0;
    AUDIO(events->getVersion(&version));
    fprintf(stderr,"FMOD runtime %08x\n",version);
    Check(version >= 0x42401, "FMOD version");
    FMOD_CAPS caps{};
    FMOD_SPEAKERMODE mode{};
    AUDIO(system->getDriverCaps(0, &caps, nullptr, nullptr, &mode));
    char driver[256]{};
    AUDIO(system->getDriverInfo(0,driver,256,nullptr));
    fprintf(stderr,"Driver %s\n",driver);
    AUDIO(system->setSpeakerMode(FMOD_SPEAKERMODE_STEREO));
    AUDIO(system->setSoftwareChannels(32));
    AUDIO(system->setDSPBufferSize(1024,4));
    AUDIO(system->setSoftwareFormat(48000, FMOD_SOUND_FORMAT_PCM16, 0, 0, FMOD_DSP_RESAMPLER_LINEAR));
    events->setPluginPath(nullptr); // Mirrors initialization, even on builds rejecting a null path.
    AUDIO(system->setStreamBufferSize(32768,FMOD_TIMEUNIT_RAWBYTES));
    FMOD_ADVANCEDSETTINGS advanced{};
    advanced.cbsize = sizeof(advanced);
    advanced.maxADPCMcodecs = 16;
    advanced.maxMPEGcodecs = 16;
    advanced.eventqueuesize = 1024;
    advanced.defaultDecodeBufferSize = 3200;
    AUDIO(system->setAdvancedSettings(&advanced));
    AUDIO(system->setOutput(FMOD_OUTPUTTYPE_DSOUND));
    AUDIO(events->init(64, FMOD_INIT_SOFTWARE_OCCLUSION | FMOD_INIT_VOL0_BECOMES_VIRTUAL,
                       nullptr, FMOD_EVENT_INIT_NORMAL));
    AUDIO(system->setFileSystem(Open, Close, Read, Seek, -1));
    FMOD_VECTOR pos{}, front{0,0,1}, up{0,1,0};
    AUDIO(events->set3DListenerAttributes(0, &pos, nullptr, &front, &up));
    void *out = nullptr;
    AUDIO(system->getOutputHandle(&out));
    Check(out != nullptr, "DirectSound output");
    EventProject *categoryProject = nullptr, *project = nullptr;
    AUDIO(events->load("audio_categories.fev",nullptr,&categoryProject));
    int categories = 0;
    AUDIO(events->getNumCategories(&categories));
    Check(categories > 0, "No categories");
    fprintf(csv,"kind,index,name,value\nversion,0,fmod,%08x\n",version);
    for (int i=0; i<categories; ++i) {
        EventCategory *category = nullptr;
        AUDIO(events->getCategoryByIndex(i,&category));
        char *name = nullptr;
        AUDIO(category->getInfo(nullptr,&name));
        int children = 0;
        AUDIO(category->getNumCategories(&children));
        float volume = 0;
        AUDIO(category->getVolume(&volume));
        AUDIO(category->setVolume(volume));
        fprintf(csv,"category,%d,%s,%d\n",i,name,children);
    }
    AUDIO(events->load("glo_gui.fev",nullptr,&project));
    char *name = nullptr;
    int n = 0;
    AUDIO(project->getInfo(nullptr,&name));
    AUDIO(project->getNumEvents(&n));
    Check(n > 0, "No interface events");
    fprintf(stderr,"Project %s, %d categories, %d events\n",name,categories,n);
    fprintf(csv,"project,0,%s,%d\n",name,n);
    EventProject *same = nullptr;
    AUDIO(events->getProject(name,&same));
    Check(same == project, "Project lost identity");
    int target = -1;
    for (int i=0; i<n; ++i) {
        Event *info = nullptr;
        AUDIO(project->getEventByProjectID(i, FMOD_EVENT_INFOONLY,&info));
        FMOD_EVENT_INFO details{};
        AUDIO(info->getInfo(nullptr,&name,&details));
        fprintf(csv,"event,%d,%s,%d\n",i,name,details.lengthms);
        if (!strcmp(name,"gui_button1")) target = i;
    }
    fflush(csv);
    Check(target >= 0, "Missing button event");
    Event *event = nullptr;
    AUDIO(project->getEventByProjectID(target,FMOD_EVENT_DEFAULT,&event));
    EventGroup *group = nullptr;
    AUDIO(event->getParentGroup(&group));
    AUDIO(group->getInfo(nullptr,&name));
    fprintf(csv,"group,%d,%s,1\n",target,name);
    char *prop = nullptr;
    AUDIO(event->getPropertyByIndex(FMOD_EVENTPROPERTY_NAME,&prop,false));
    Check(prop && !strcmp(prop,"gui_button1"), "Event name property");
    AUDIO(event->setCallback(Select,&cookie));
    AUDIO(event->setVolume(0.4f));
    float volume = 0.f;
    AUDIO(event->getVolume(&volume));
    Check(std::abs(volume - 0.4f) < 0.001f, "Volume round trip");
    AUDIO(event->setPaused(true));
    AUDIO(event->start());
    bool paused = false;
    AUDIO(event->getPaused(&paused));
    Check(paused,"Pause state");
    AUDIO(event->setPaused(false));
    bool playing = false, active = false;
    for (int tick=0; tick<70; ++tick) {
        AUDIO(events->update());
        FMOD_EVENT_STATE status = 0;
        FMOD_RESULT r = event->getState(&status);
        if (r == FMOD_ERR_INVALID_HANDLE && playing) break;
        AUDIO(r);
        playing |= bool(status & FMOD_EVENT_STATE_PLAYING);
        active |= bool(status & FMOD_EVENT_STATE_CHANNELSACTIVE);
        if (playing && !(status & FMOD_EVENT_STATE_PLAYING)) break;
        Sleep(10);
    }
    fprintf(stderr,"Playing %u active voices %u\n", unsigned(playing),unsigned(active));
    Check(playing && active, "Interface sound never reached an active channel");
    fprintf(csv,"played,%d,%s,%d\n",target,prop,int(active));
    FMOD_EVENT_SYSTEMINFO info{};
    FMOD_EVENT_WAVEBANKINFO banks[80]{};
    info.maxwavebanks = 80;
    info.wavebankinfo = banks;
    AUDIO(events->getInfo(&info));
    Check(info.maxwavebanks > 0 && info.maxwavebanks <= 80,"No wavebanks");
    for (int j = 0; j<info.maxwavebanks; ++j)
        fprintf(csv,"bank,%d,%s,%d\n",j,banks[j].name,banks[j].type);
    int live = 0, peak = 0;
    AUDIO(FMOD_Memory_GetStats(&live,&peak));
    Check(live > 0 && peak >= live,"Memory counters");
    if (movies) {
        std::ifstream list(movies);
        std::string path;
        Check(bool(std::getline(list,path)), "Missing Bink test movie");
        Check(BinkSetSoundSystem(BinkOpenDirectSound,out) != 0, "Bink cannot use FMOD device");
        auto *movie = BinkOpen(path.c_str(), 0);
        Check(movie && movie->soundTrackCount > 0,"No Bink audio track");
        fprintf(csv,"movie,0,tracks,%u\n",movie->soundTrackCount);
        BinkDoFrame(movie);
        BinkClose(movie);
    }
    AUDIO(project->release());
    if (!voice.empty()) TestSpeech(events,csv);
    AUDIO(categoryProject->release());
    AUDIO(events->release());
    fprintf(stderr,"File callbacks open %u close %u read %u seek %u bytes %u selection %u\n",
            opens.load(),closes.load(),reads.load(),seeks.load(),bytes.load(),selections.load());
    Check(opens && opens == closes && reads && bytes && seeks,"File callbacks incomplete");
}
} // namespace

int main(int argc,char **argv)
{
    if (argc < 3 || argc > 5) return 2;
    root = argv[1];
    if (argc == 5) voice = argv[4];
    try {
        std::unique_ptr<FILE, decltype(&fclose)> csv(fopen(argv[2],"wb"),fclose);
        Check(bool(csv), "Open audio report");
        Test(csv.get(),argc >= 4 ? argv[3] : nullptr);
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr,"Audio test failed. %s\n",e.what());
        return 1;
    }
}
