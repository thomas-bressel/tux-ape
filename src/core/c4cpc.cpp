#include "core/c4cpc.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/cartridge.h"
#include "core/files.h"

namespace tuxape {

namespace {

constexpr int kStatusPage = 0x1F;
constexpr uint8_t kKnock[4] = {0x15, 0x0A, 0x15, 0x0A};

bool logging()
{
    static const bool on = std::getenv("TUXAPE_C4CPC_LOG") != nullptr;
    return on;
}

std::string lower(std::string text)
{
    for (char& c : text)
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return text;
}

}  // namespace

C4cpc::C4cpc()
    : ram_(static_cast<size_t>(kPages) * kPageSize, 0xFF)
{
}

bool C4cpc::insertCard(const std::filesystem::path& folder, std::string* error)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        if (error)
            *error = "not a folder: " + folder.string();
        return false;
    }
    card_ = folder;
    return true;
}

void C4cpc::removeCard()
{
    card_.clear();
}

std::filesystem::path C4cpc::slotFile(int slot) const
{
    if (card_.empty())
        return {};
    static const char* const kDigits = "0123456789ABCDEF";
    const std::filesystem::path folder = card_ / "_C4CPC" / std::string(1, kDigits[slot & 15]);
    std::error_code ec;
    std::vector<std::filesystem::path> found;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = lower(it->path().filename().string());
        if (it->is_regular_file(ec) && (name.ends_with(".cpr") || name.ends_with(".bin")))
            found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    return found.empty() ? std::filesystem::path() : found.front();
}

void C4cpc::powerOn()
{
    knockStep_ = 0;
    command_ = -1;
    parameters_.clear();
    restart_ = false;
    std::fill(ram_.begin(), ram_.end(), 0xFF);
    loaded_.clear();
    // The menu starts in the folder it was loaded from.
    static const char* const kDigits = "0123456789ABCDEF";
    folder_ = std::string("/_C4CPC/") + kDigits[switches_ & 15];
    block_ = 0;
    entries_.clear();
    const std::filesystem::path file = slotFile(switches_);
    if (!file.empty())
        load(file);
}

std::filesystem::path C4cpc::onCard(const std::string& path) const
{
    std::filesystem::path out = card_;
    std::string part;
    for (const char c : path + "/") {
        if (c != '/') {
            part += c;
            continue;
        }
        if (part == "..")
            out = out == card_ ? out : out.parent_path();
        else if (!part.empty() && part != ".")
            out /= part;
        part.clear();
    }
    return out;
}

void C4cpc::readFolder()
{
    entries_.clear();
    block_ = 0;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(onCard(folder_), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || name[0] == '.')
            continue;
        const bool directory = it->is_directory(ec);
        const std::string low = lower(name);
        if (!directory && !(low.ends_with(".cpr") || low.ends_with(".bin")))
            continue;
        entries_.push_back({name, directory});
    }
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        if (a.directory != b.directory)
            return a.directory;
        return lower(a.name) < lower(b.name);
    });
}

// A block of the folder, in page &1F: the entries, 64 bytes each from
// &0000 (their FAT attributes at +8, their names at +9); at &3E80 the
// order they are shown in; at &3F7A whether there is more before (bit 1),
// after (bit 0) and a folder above (bit 2); at &3F7B how many there are,
// at &3F7C how many the folder holds.
void C4cpc::giveBlock(std::span<uint8_t> memory)
{
    constexpr int kBlock = 250, kStride = 247;
    uint8_t* page = &memory[static_cast<size_t>(kStatusPage) * kPageSize];
    std::fill_n(page, 0x3FF0, 0);
    const int total = static_cast<int>(entries_.size());
    const int first = block_ * kStride;
    const int count = std::clamp(total - first, 0, kBlock);
    for (int i = 0; i < count; ++i) {
        const Entry& entry = entries_[static_cast<size_t>(first + i)];
        uint8_t* at = page + i * 64;
        at[8] = entry.directory ? 0x10 : 0x20;
        std::copy_n(entry.name.begin(), std::min<size_t>(entry.name.size(), 54), at + 9);
        page[0x3E80 + i] = static_cast<uint8_t>(i);
    }
    page[0x3F7A] = static_cast<uint8_t>((first + kBlock < total ? 0x01 : 0) | (block_ > 0 ? 0x02 : 0)
                                        | (folder_ != "/" && !folder_.empty() ? 0x04 : 0));
    page[0x3F7B] = static_cast<uint8_t>(count);
    page[0x3F7C] = static_cast<uint8_t>(total);
    page[0x3F7D] = static_cast<uint8_t>(total >> 8);
}

bool C4cpc::load(const std::filesystem::path& file)
{
    const auto bytes = readFile(file);
    if (!bytes)
        return false;
    // A CPR's pages where its chunks say; a BIN file from the start.
    std::vector<uint8_t> pages;
    if (const auto cartridge = Cartridge::parseCpr(*bytes))
        pages = cartridge->data;
    else
        pages = *bytes;
    std::copy_n(pages.begin(), std::min(pages.size(), ram_.size()), ram_.begin());
    loaded_ = file.filename().string();
    return true;
}

bool C4cpc::takeRestart()
{
    const bool restart = restart_;
    restart_ = false;
    return restart;
}

void C4cpc::read(int page, uint16_t offset, std::span<uint8_t> memory)
{
    // Only &3F00-&3FFF of pages &15 and &0A make a byte.
    if ((offset & 0x3F00) != 0x3F00) {
        knockStep_ = 0;
        return;
    }
    const uint8_t low = static_cast<uint8_t>(offset);
    if (page == kKnock[knockStep_] && (knockStep_ == 0 || low == knockValue_)) {
        knockValue_ = low;
        if (++knockStep_ == 4) {
            knockStep_ = 0;
            received(knockValue_, memory);
        }
    } else if (page == kKnock[0]) {
        knockValue_ = low;
        knockStep_ = 1;
    } else {
        knockStep_ = 0;
    }
}

void C4cpc::answer(std::span<uint8_t> memory, uint8_t status)
{
    const size_t at = static_cast<size_t>(kStatusPage) * kPageSize;
    if (memory.size() < at + kPageSize)
        return;
    memory[at + 0x3FFF] = status;
    memory[at + 0x3FFE] = 0;
}

void C4cpc::received(uint8_t byte, std::span<uint8_t> memory)
{
    if (logging())
        std::fprintf(stderr, "c4cpc: %s %02X\n", command_ < 0 ? "command" : "parameter", byte);
    const size_t data = static_cast<size_t>(kStatusPage) * kPageSize;
    if (memory.size() < data + kPageSize)
        return;
    auto text = [&](const std::string& s) {
        std::fill_n(memory.begin() + static_cast<ptrdiff_t>(data), 0x100, 0);
        std::copy(s.begin(), s.end(), memory.begin() + static_cast<ptrdiff_t>(data));
    };

    if (command_ >= 0) {
        parameters_.push_back(byte);
        uint8_t status = 0x80;
        switch (command_) {
        case 0x97: {  // a path, to the zero
            if (byte != 0) {
                answer(memory, 0x8C);
                return;
            }
            std::string path(parameters_.begin(), parameters_.end() - 1);
            while (path.size() > 1 && path.back() == '/')
                path.pop_back();
            folder_ = path.empty() ? "/" : path;
            readFolder();
            break;
        }
        case 0x07:  // what is listed
            filter_ = byte;
            break;
        case 0x81: {  // an entry of the block chosen: a folder entered, a cartridge started
            const size_t index = static_cast<size_t>(block_) * 247 + byte;
            status = 0x8F;
            if (index >= entries_.size())
                break;
            const Entry entry = entries_[index];
            if (entry.directory) {
                folder_ = (folder_ == "/" ? "" : folder_) + "/" + entry.name;
                readFolder();
                status = 0x80;
            } else if (load(onCard(folder_) / entry.name)) {
                // Loaded: the machine starts again on it.
                status = 0x81;
                restart_ = true;
            }
            break;
        }
        default:
            break;
        }
        if (logging())
            std::fprintf(stderr, "c4cpc: command %02X done with %zu parameter(s), status %02X\n", command_, parameters_.size(), status);
        command_ = -1;
        answer(memory, status);
        return;
    }

    switch (byte) {
    case 0x00:  // is there a card
        answer(memory, card_.empty() ? 0x8F : 0x80);
        break;
    case 0x40:  // end of a command
        answer(memory, 0x80);
        break;
    case 0x08:  // the firmware's version
        text("1_00_03");
        answer(memory, 0x80);
        break;
    case 0x0A:  // the folder being browsed
        text(folder_);
        answer(memory, 0x80);
        break;
    case 0x97:  // browse a folder: its path follows
    case 0x07:  // what is listed: a byte follows
    case 0x81:  // start a cartridge: its entry follows
        command_ = byte;
        parameters_.clear();
        answer(memory, 0x8C);
        break;
    case 0x01:  // the folder's first block
        if (entries_.empty())
            readFolder();
        block_ = 0;
        giveBlock(memory);
        answer(memory, 0x80);
        break;
    case 0x02:  // the next block
    case 0x03:  // the one before
        if (byte == 0x02 ? (block_ + 1) * 247 < static_cast<int>(entries_.size()) : block_ > 0) {
            block_ += byte == 0x02 ? 1 : -1;
            giveBlock(memory);
            answer(memory, 0x80);
        } else {
            answer(memory, 0x8F);
        }
        break;
    case 0x09: {  // the folder above
        const size_t slash = folder_.find_last_of('/');
        folder_ = slash == 0 || slash == std::string::npos ? "/" : folder_.substr(0, slash);
        readFolder();
        answer(memory, 0x80);
        break;
    }
    default:
        answer(memory, 0x80);
        break;
    }
}

}  // namespace tuxape
