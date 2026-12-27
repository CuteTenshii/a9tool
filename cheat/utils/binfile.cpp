#include "binfile.h"
#include <windows.h>
#include <cstdio>

namespace {

struct Header {
    uint32_t format;
    uint32_t size;
    uint32_t checksum;
};

constexpr uint32_t kMaxSize = 16 * 1024 * 1024;

// FNV-1a
uint32_t checksum(const std::vector<uint8_t>& data) {
    uint32_t hash = 0x811c9dc5u;
    for (const uint8_t byte : data) hash = (hash ^ byte) * 0x01000193u;
    return hash;
}

} // namespace

void binfile::Writer::put(const std::string& text) {
    put(static_cast<uint32_t>(text.size()));
    m_data.insert(m_data.end(), text.begin(), text.end());
}

bool binfile::Writer::save(const char* path, uint32_t format) const {
    const std::string temporary = std::string(path) + ".tmp";
    FILE* f = fopen(temporary.c_str(), "wb");
    if (!f) return false;
    const Header header{ format, static_cast<uint32_t>(m_data.size()), checksum(m_data) };
    bool written = fwrite(&header, sizeof(header), 1, f) == 1 &&
                   fwrite(m_data.data(), 1, m_data.size(), f) == m_data.size();
    written = fclose(f) == 0 && written;
    if (written && MoveFileExA(temporary.c_str(), path, MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileA(temporary.c_str());
    return false;
}

bool binfile::Reader::load(const char* path, uint32_t format) {
    m_data.clear();
    m_position = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    Header header{};
    bool valid = fread(&header, sizeof(header), 1, f) == 1 && header.format == format &&
                 header.size <= kMaxSize;
    if (valid) {
        m_data.resize(header.size);
        valid = fread(m_data.data(), 1, m_data.size(), f) == m_data.size() &&
                checksum(m_data) == header.checksum;
    }
    fclose(f);
    if (!valid) m_data.clear();
    return valid;
}

bool binfile::Reader::get(std::string& text) {
    uint32_t size = 0;
    if (!get(size) || m_data.size() - m_position < size) return false;
    text.assign(reinterpret_cast<const char*>(m_data.data()) + m_position, size);
    m_position += size;
    return true;
}
