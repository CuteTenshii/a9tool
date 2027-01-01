#pragma once
#include <cstddef>

// The files this tool keeps between sessions.
namespace data_file {

// Where the file with this name belongs; false when there is no usable folder.
bool path(const char* name, char* out, size_t size);

} // namespace data_file
