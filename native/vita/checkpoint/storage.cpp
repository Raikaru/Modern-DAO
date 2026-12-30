#include "wire.h"
#include <cerrno>
#include <cstdio>
#include <limits>
#ifdef DAO_VITA_CHECKPOINT
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#else
#include <filesystem>
#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
#endif

namespace dao::vita::adventure::checkpoint {
namespace {
using namespace wire;
constexpr unsigned magic = 0x314a5644; // DVJ1
constexpr unsigned version = 1, migratedVersion = 2;

void io(bool ok)
{
    if (!ok) throw std::runtime_error("Campaign checkpoint storage error");
}

// Missing files are ordinary empty slots. Permission, device and read
// failures propagate so saving can never mistake them for an empty slot.
class File {
#ifdef DAO_VITA_CHECKPOINT
    SceUID fd{-1};
#else
    std::FILE *fd{};
#endif
public:
    File(const std::string &path,bool write)
    {
#ifdef DAO_VITA_CHECKPOINT
        const int mode = write ? SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC : SCE_O_RDONLY;
        fd = sceIoOpen(path.c_str(),mode,0600);
        constexpr unsigned notFound = 0x80010002u; // SceIofilemgr ENOENT
        if (fd < 0) io(!write && unsigned(fd) == notFound);
#else
        fd = std::fopen(path.c_str(),write ? "wb" : "rb");
        if (!fd) io(!write && errno == ENOENT);
#endif
    }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File()
    {
#ifdef DAO_VITA_CHECKPOINT
        if (fd >= 0) sceIoClose(fd);
#else
        if (fd) std::fclose(fd);
#endif
    }
    bool open() const
    {
#ifdef DAO_VITA_CHECKPOINT
        return fd >= 0;
#else
        return fd != nullptr;
#endif
    }
    unsigned read(Byte *buffer,unsigned size)
    {
#ifdef DAO_VITA_CHECKPOINT
        const auto n = sceIoRead(fd,buffer,size);
        io(n >= 0);
#else
        const auto n = std::fread(buffer,1,size,fd);
        io(!std::ferror(fd));
#endif
        return unsigned(n);
    }
    void exact(Byte *buffer,unsigned size)
    {
        while (size) {
            const auto n = read(buffer,size);
            require(n > 0);
            buffer += n;
            size -= n;
        }
    }
    void write(const Byte *buffer,unsigned size)
    {
        while (size) {
#ifdef DAO_VITA_CHECKPOINT
            const auto n = sceIoWrite(fd,buffer,size);
#else
            const auto n = std::fwrite(buffer,1,size,fd);
#endif
            io(n > 0);
            buffer += n;
            size -= unsigned(n);
        }
    }
    void commit()
    {
#ifdef DAO_VITA_CHECKPOINT
        io(sceIoSyncByFd(fd,0) >= 0);
        io(sceIoClose(std::exchange(fd,-1)) >= 0);
#else
        io(std::fflush(fd) == 0);
#ifdef _WIN32
        io(::_commit(::_fileno(fd)) == 0);
#else
        io(::fsync(::fileno(fd)) == 0);
#endif
        io(std::fclose(std::exchange(fd,nullptr)) == 0);
#endif
    }
};

void makeDirectory(const std::string &root)
{
#ifdef DAO_VITA_CHECKPOINT
    if (sceIoMkdir(root.c_str(),0700) < 0) {
        SceIoStat stat{};
        io(sceIoGetstat(root.c_str(),&stat) >= 0 && SCE_S_ISDIR(stat.st_mode));
    }
#else
    std::error_code ec;
    std::filesystem::create_directory(root,ec);
    io(!ec);
#endif
}

// The destination is always the inactive generation. Filesystems without
// replace-by-rename can lose that backup during publication, but the
// latest complete generation stays in place throughout.
void publish(const std::string &root,const std::string &temp,const std::string &dest)
{
#ifdef DAO_VITA_CHECKPOINT
    if (sceIoRename(temp.c_str(),dest.c_str()) < 0) {
        io(sceIoRemove(dest.c_str()) >= 0);
        io(sceIoRename(temp.c_str(),dest.c_str()) >= 0);
    }
    const auto colon = root.find(':');
    if (colon != root.npos) io(sceIoSync(root.substr(0,colon+1).c_str(),0) >= 0);
#elif defined(_WIN32)
    (void)root;
    if (std::rename(temp.c_str(),dest.c_str()) != 0) {
        io(std::remove(dest.c_str()) == 0);
        io(std::rename(temp.c_str(),dest.c_str()) == 0);
    }
#else
    io(std::rename(temp.c_str(),dest.c_str()) == 0);
    const auto directory = ::open(root.c_str(),O_RDONLY|O_DIRECTORY);
    io(directory >= 0);
    const auto synced = ::fsync(directory);
    const auto closed = ::close(directory);
    io(synced == 0 && closed == 0);
#endif
}

void putDraft(Writer &out,const creation::Draft &draft)
{
    const auto &id = draft.identity;
    for (int value : {id.race,id.gender,id.classId,id.background,id.soundset}) out.word(value);
    out.text(id.name);
    out.text(id.preset);
    for (int value : draft.spent) out.byte(value);
    for (const auto *list : {&draft.skills,&draft.talents}) {
        out.byte(unsigned(list->size()));
        for (int value : *list) out.word(value);
    }
}

creation::Draft getDraft(Reader &in)
{
    creation::Draft draft;
    auto &id = draft.identity;
    id.race = int(in.word());
    id.gender = int(in.word());
    id.classId = int(in.word());
    id.background = int(in.word());
    id.soundset = int(in.word());
    id.name = in.text();
    id.preset = in.text();
    for (int &value : draft.spent) value = in.byte();
    for (auto *list : {&draft.skills,&draft.talents}) {
        auto n = in.byte();
        require(n <= 16);
        while (n--) list->push_back(int(in.word()));
    }
    return draft;
}

struct Metadata {
    Identity identity;
    std::optional<creation::Draft> draft;
    std::uint64_t generation{};
    unsigned bytes{}, finalStamp{};
    Counts count;
    unsigned legacyTicks{};
};
Header encode(unsigned slot,const Metadata &meta)
{
    Header bytes{};
    Writer out{bytes.data(),headerBytes};
    out.word(magic);
    out.word(meta.legacyTicks ? migratedVersion : version);
    out.word(slot);
    out.word(unsigned(meta.generation));
    out.word(unsigned(meta.generation>>32));
    out.word(meta.bytes);
    out.word(meta.count.ticks);
    out.word(meta.count.events);
    out.word(meta.finalStamp);
    out.word(meta.identity.revision);
    for (auto word : meta.identity.seed) out.word(word);
    out.text(meta.identity.content);
    out.byte(meta.draft.has_value());
    if (meta.draft) putDraft(out,*meta.draft);
    if (meta.legacyTicks) out.word(meta.legacyTicks);
    return bytes;
}

Metadata decodeHeader(const Header &header,unsigned slot)
{
    Reader in{header.data(),headerBytes};
    require(in.word()==magic);
    const unsigned format=in.word();
    require((format==version || format==migratedVersion) && in.word()==slot);
    Metadata meta;
    meta.generation = in.word();
    meta.generation |= std::uint64_t(in.word()) << 32;
    meta.bytes = in.word();
    meta.count.ticks = in.word();
    meta.count.events = in.word();
    require(meta.generation && meta.bytes <= maxPayload && meta.count.ticks <= maxTicks &&
            meta.count.events >= meta.count.ticks &&
            meta.count.events-meta.count.ticks <= meta.bytes);
    meta.finalStamp = in.word();
    meta.identity.revision = in.word();
    for (auto &word : meta.identity.seed) word = in.word();
    meta.identity.content = in.text();
    if (in.flag()) meta.draft = getDraft(in);
    if (format==migratedVersion) {
        meta.legacyTicks=in.word();
        require(meta.legacyTicks && meta.legacyTicks<=meta.count.ticks && meta.identity.revision>1);
    }
    validate(meta.identity,meta.draft);
    while (in.pos < in.size) require(in.byte() == 0);
    return meta;
}

// Verify the compressed event stream in one page of scratch memory.
// The same parser drives the live replay cursor. Long idle runs only
// advance the counts, so inspection never simulates a million ticks.
struct Image {
    Status status{Status::empty};
    Metadata meta;
    std::string area;
    unsigned crc{};
    Tail tail;
};
Image read(const std::string &path,unsigned slot,Pages *capture = nullptr)
{
    File file(path,false);
    if (!file.open()) return {};
    Image image;
    try {
        Header header;
        file.exact(header.data(),headerBytes);
        Digest crc;
        crc.bytes(header.data(),headerBytes);
        image.meta = decodeHeader(header,slot);
        auto &tail = image.tail;
        auto buffer = std::make_unique<Byte[]>(pageBytes+maxRecord);
        unsigned remaining = image.meta.bytes, start = 0, end = 0;
        Counts seen;
        Event event;
        while (remaining || start < end) {
            if (remaining && end-start < maxRecord) {
                if (end != start) std::memmove(buffer.get(),buffer.get()+start,end-start);
                end -= start;
                start = 0;
                const auto n = std::min(remaining,pageBytes);
                file.exact(buffer.get()+end,n);
                crc.bytes(buffer.get()+end,n);
                if (capture) capture->append(buffer.get()+end,n);
                end += n;
                remaining -= n;
            }
            Reader in{buffer.get()+start,std::min(maxRecord,end-start)};
            const bool run = in.data[0] == repeat;
            require(!run || (tail.tick && tail.run == noRun));
            const auto count = decode(in,tail.controls,event);
            if (event.kind==Kind::transition && event.committed) image.area=event.area;
            start += in.pos;
            tail.tick = event.kind == Kind::tick;
            tail.run = run ? image.meta.bytes-remaining-(end-start)-4 : noRun;
            seen.events += count;
            if (tail.tick) seen.ticks += count;
            require(seen.ticks <= maxTicks);
        }
        require(seen.events == image.meta.count.events && seen.ticks == image.meta.count.ticks);
        Byte footer[4];
        file.exact(footer,4);
        image.crc = Reader{footer,4}.word();
        require(image.crc == crc.value() && !file.read(footer,1));
        image.status = Status::ready;
    } catch (const FormatError &) {
        image.status = Status::corrupt;
    }
    return image;
}

struct Slot {
    std::string paths[2],temp;
    Image images[2];
    unsigned current{};
    Slot(const std::string &root,unsigned slot)
    {
        if (slot >= slotCount) throw std::out_of_range("Invalid checkpoint slot");
        const auto base = root+"/slot"+char('0'+slot);
        temp = base+".tmp";
        for (unsigned i : {0u,1u}) {
            paths[i] = base+(i ? "-b.dvj" : "-a.dvj");
            images[i] = read(paths[i],slot);
        }
        if (images[1].status == Status::ready &&
            (images[0].status != Status::ready ||
             images[1].meta.generation > images[0].meta.generation)) current = 1;
    }
    Info info(const Identity &expected,unsigned legacyRevision) const
    {
        auto compatible=[&](const Identity &candidate) {
            if (candidate==expected) return true;
            return legacyRevision && legacyRevision<expected.revision &&
                   candidate.revision==legacyRevision && candidate.content==expected.content &&
                   candidate.seed==expected.seed;
        };
        const auto &newest = images[current];
        const auto &other = images[1-current];
        Info result;
        if (newest.status != Status::ready) {
            if (newest.status == Status::corrupt || other.status == Status::corrupt)
                result.status = Status::corrupt;
            return result;
        }
        const auto &meta = newest.meta;
        result.status = compatible(meta.identity) ? Status::ready : Status::incompatible;
        result.generation = meta.generation;
        result.ticks = meta.count.ticks;
        result.events = meta.count.events;
        result.hasDraft = meta.draft.has_value();
        result.hasPrevious = other.status == Status::ready && compatible(other.meta.identity) &&
                             other.meta.generation < meta.generation;
        result.recovered = other.status == Status::corrupt;
        return result;
    }
};
} // namespace

Store::Store(std::string directory) : root(std::move(directory))
{
    if (root.empty() || root.find('\0') != root.npos)
        throw std::invalid_argument("Invalid local checkpoint directory");
}

Info Store::inspect(unsigned slot,const Identity &expected,unsigned legacyRevision) const
{
    wire::validate(expected,{});
    return Slot(root,slot).info(expected,legacyRevision);
}

SlotSummary Store::describe(unsigned slot,const Identity &expected,unsigned legacyRevision) const
{
    wire::validate(expected,{});
    const Slot pair(root,slot);
    SlotSummary summary;
    summary.info=pair.info(expected,legacyRevision);
    auto title=[&](unsigned index) {
        const auto &file=pair.images[index];
        const auto &draft=file.meta.draft;
        return SlotTitle{draft ? draft->identity.name : std::string{},file.area};
    };
    if (summary.info.status==Status::ready) summary.current=title(pair.current);
    if (summary.info.hasPrevious) summary.previous=title(1-pair.current);
    return summary;
}

namespace {
constexpr unsigned arrivalMagic=0x31415644; // DVA1 in a private slot .arrival file
using ArrivalHeader=std::array<Byte,36>;

std::string arrivalName(const std::string &root,unsigned slot,std::uint64_t generation)
{
    require(slot<slotCount);
    return root+"/slot"+char('0'+slot)+(generation%2 ? "-a.arrival" : "-b.arrival");
}

void writeArrival(const std::string &root,unsigned slot,std::uint64_t generation,
                  unsigned journalCrc,const Arrival &entry)
{
    require(!entry.data.empty() && entry.data.size()<=maxFileBytes);
    ArrivalHeader head{};
    Writer out{head.data(),unsigned(head.size())};
    out.word(arrivalMagic);
    out.word(slot);
    out.word(unsigned(generation));
    out.word(unsigned(generation>>32));
    out.word(journalCrc);
    out.word(entry.events);
    out.word(entry.ticks);
    out.word(entry.stamp);
    out.word(unsigned(entry.data.size()));
    Digest digest;
    digest.bytes(head.data(),head.size()).bytes(entry.data.data(),entry.data.size());
    const auto name=arrivalName(root,slot,generation);
    const auto temp=name+".tmp";
    {
        File file(temp,true);
        file.write(head.data(),unsigned(head.size()));
        file.write(entry.data.data(),unsigned(entry.data.size()));
        Byte checksum[4];
        Writer{checksum,4}.word(digest.value());
        file.write(checksum,4);
        file.commit();
    }
    publish(root,temp,name);
}
} // namespace

std::optional<Arrival> Store::arrival(unsigned slot,const Saved &saved) const
{
    try {
        File file(arrivalName(root,slot,saved.generation),false);
        if (!file.open()) return {};
        ArrivalHeader head;
        file.exact(head.data(),unsigned(head.size()));
        Reader in{head.data(),unsigned(head.size())};
        require(in.word()==arrivalMagic && in.word()==slot);
        require(in.word()==unsigned(saved.generation) && in.word()==unsigned(saved.generation>>32));
        require(in.word()==saved.checksum);
        Arrival entry;
        entry.events=in.word();
        entry.ticks=in.word();
        entry.stamp=in.word();
        const auto size=in.word();
        require(entry.events>0 && entry.events<=saved.journal.events() &&
                entry.ticks<=saved.journal.ticks() && size && size<=maxFileBytes);
        entry.data.resize(size);
        file.exact(entry.data.data(),size);
        Byte checksum[4],extra{};
        file.exact(checksum,4);
        Digest digest;
        digest.bytes(head.data(),head.size()).bytes(entry.data.data(),size);
        require(Reader{checksum,4}.word()==digest.value() && file.read(&extra,1)==0);
        return entry;
    } catch (const std::exception &) {
        // Losing the speed-up never invalidates a complete DVJ1 save.
        return {};
    }
}

std::uint64_t Store::save(unsigned slot,const Journal &journal,std::uint32_t finalStamp,
                          const Arrival *entry) const
{
    const auto &data = *journal.data;
    if (data.overflowed) throw std::length_error("Incomplete checkpoint journal");
    const Slot pair(root,slot);
    const auto &current = pair.images[pair.current];
    const bool exists = current.status == Status::ready;
    const std::uint64_t generation = exists ? current.meta.generation+1 : 1;
    if (!generation) throw std::overflow_error("Checkpoint generation limit");
    const auto destination = exists ? 1-pair.current : 0;
    const auto header = encode(slot,{data.identity,data.draft,generation,data.pages.size,
                                     finalStamp,data.count,data.legacyTicks});
    makeDirectory(root);
    Digest digest;
    {
        File output(pair.temp,true);
        auto write = [&](const Byte *p,unsigned n) {
            output.write(p,n);
            digest.bytes(p,n);
        };
        write(header.data(),headerBytes);
        unsigned remaining = data.pages.size;
        for (const auto &block : data.pages.blocks) {
            const auto n = std::min(remaining,pageBytes);
            write(block.get(),n);
            remaining -= n;
        }
        Byte footer[4];
        Writer{footer,4}.word(digest.value());
        output.write(footer,4);
        output.commit();
    }
    const auto check = read(pair.temp,slot);
    io(check.status == Status::ready && check.crc == digest.value() &&
       check.meta.generation == generation);
    publish(root,pair.temp,pair.paths[destination]);
    if (entry && entry->events && entry->events<=journal.events() &&
        entry->ticks<=journal.ticks() && !entry->data.empty()) {
        try {
            writeArrival(root,slot,generation,check.crc,*entry);
        } catch (const std::exception &) {
            // The journal is already durable. A later load can replay it.
        }
    }
    return generation;
}

Saved Store::load(unsigned slot,const Identity &expected,bool previous,unsigned legacyRevision) const
{
    wire::validate(expected,{});
    const Slot pair(root,slot);
    const auto info = pair.info(expected,legacyRevision);
    if (previous && !info.hasPrevious) throw std::runtime_error("No previous campaign checkpoint");
    if (!previous && info.status == Status::incompatible)
        throw std::runtime_error("Incompatible campaign checkpoint");
    if (!previous && info.status != Status::ready)
        throw std::runtime_error("No usable campaign checkpoint");
    const unsigned selected = previous ? 1-pair.current : pair.current;
    const auto &image = pair.images[selected];
    Journal journal(image.meta.identity,image.meta.draft);
    auto &data = *journal.data;
    const auto loaded = read(pair.paths[selected],slot,&data.pages);
    io(loaded.status == Status::ready && loaded.crc == image.crc &&
       loaded.meta.generation == image.meta.generation && loaded.meta.identity == image.meta.identity);
    data.tail = loaded.tail;
    data.count = loaded.meta.count;
    data.legacyTicks = loaded.meta.legacyTicks;
    return {std::move(journal),loaded.meta.finalStamp,loaded.meta.generation,info.recovered,loaded.crc};
}
} // namespace dao::vita::adventure::checkpoint
