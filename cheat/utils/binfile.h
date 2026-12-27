#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

// Small binary files: a header with a format tag and a checksum, then the data.
namespace binfile {

class Writer {
public:
    template<typename T>
    void put(const T& value) {
        static_assert(std::is_arithmetic_v<T>, "write structs field by field, padding is not data");
        const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
        m_data.insert(m_data.end(), bytes, bytes + sizeof(T));
    }
    void put(const std::string& text);

    // Replaces the file in one step, so a crash leaves either the old or the new one.
    bool save(const char* path, uint32_t format) const;

private:
    std::vector<uint8_t> m_data;
};

class Reader {
public:
    // False when the file is missing, damaged or of another format.
    bool load(const char* path, uint32_t format);

    // False when there is not enough data left.
    template<typename T>
    bool get(T& value) {
        static_assert(std::is_arithmetic_v<T>, "read structs field by field, padding is not data");
        if (m_data.size() - m_position < sizeof(T)) return false;
        std::memcpy(&value, m_data.data() + m_position, sizeof(T));
        m_position += sizeof(T);
        return true;
    }
    bool get(std::string& text);

private:
    std::vector<uint8_t> m_data;
    size_t               m_position = 0;
};

} // namespace binfile
