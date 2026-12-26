#pragma once
#include <map>
#include <string>

namespace metalrtx_pack {

/// Lightweight pure C++17 ZIP reader backed by zlib (methods: 0=store, 8=deflate).
/// Parses the central directory cleanly to load Iris `.zip` shader packs on both
/// iOS and Linux with zero external dependencies beyond `-lz`.
bool read_zip_entries(const std::string& zip_path,
                      std::map<std::string, std::string>& out_entries,
                      std::string& error_out);

} // namespace metalrtx_pack
