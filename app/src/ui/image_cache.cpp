// SPDX-License-Identifier: GPL-3.0-only

#include "image_cache.hpp"
#include "lunaone_mark_png.hpp"
#include "core/app_paths.hpp"
#include "core/http_client.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace lunanx::ui
{
namespace
{
namespace fs = std::filesystem;

constexpr std::uintmax_t kMostBytes = 160ull * 1024 * 1024;
constexpr std::size_t kMostFiles = 1500;
constexpr std::size_t kLargestPicture = 8 * 1024 * 1024;

std::mutex g_mutex;
bool g_pruned = false;

// Two 64-bit FNV-1a sums of the address, from different starts: a name of
// 32 hexadecimal digits that no two addresses share in practice.
std::string FileName(const std::string& address)
{
    std::uint64_t first = 0xcbf29ce484222325ull, second = 0x84222325cbf29ce4ull;
    for (const unsigned char c : address)
    {
        first = (first ^ c) * 0x100000001b3ull;
        second = (second ^ (c + 0x5bu)) * 0x100000001b3ull;
    }
    char name[40];
    std::snprintf(name, sizeof name, "%016llx%016llx.img", static_cast<unsigned long long>(first),
                  static_cast<unsigned long long>(second));
    return name;
}

// The folder, created at first use; the oldest pictures leave once a launch.
fs::path Folder()
{
    std::error_code error;
    const fs::path folder = fs::path(AppHomePath()) / "cache" / "artwork";
    fs::create_directories(folder, error);
    std::lock_guard lock(g_mutex);
    if (g_pruned) return folder;
    g_pruned = true;
    struct Entry
    {
        fs::path path;
        fs::file_time_type time;
        std::uintmax_t size;
    };
    std::vector<Entry> entries;
    std::uintmax_t total = 0;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
        if (!it->is_regular_file(error)) continue;
        if (it->path().extension() == ".tmp")
        {
            fs::remove(it->path(), error);
            continue;
        }
        Entry entry {it->path(), it->last_write_time(error), it->file_size(error)};
        total += entry.size;
        entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.time < b.time; });
    std::size_t count = entries.size();
    for (const auto& entry : entries)
    {
        if (count <= kMostFiles && total <= kMostBytes) break;
        if (fs::remove(entry.path, error))
        {
            total -= entry.size;
            --count;
        }
    }
    return folder;
}
} // namespace

bool AllowedImageAddress(const std::string& address)
{
    if (!address.starts_with("https://")) return false;
    const auto end = address.find_first_of("/?#", 8);
    auto host = address.substr(8, end == std::string::npos ? std::string::npos : end - 8);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return host.ends_with(".media-amazon.com") || host.ends_with(".images-amazon.com");
}

std::string CachedImage(const std::string& address)
{
    try
    {
        const auto path = Folder() / FileName(address);
        std::ifstream file(path, std::ios::binary);
        if (!file) return {};
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (bytes.empty() || bytes.size() > kLargestPicture) return {};
        // Used again: the last to leave.
        std::error_code error;
        fs::last_write_time(path, fs::file_time_type::clock::now(), error);
        return bytes;
    }
    catch (const std::exception&)
    {
        return {};
    }
}

void KeepImage(const std::string& address, const std::string& bytes)
{
    if (bytes.empty() || bytes.size() > kLargestPicture) return;
    try
    {
        const auto folder = Folder();
        const auto path = folder / FileName(address);
        // Written beside, then renamed: never a half picture under its name.
        auto temporary = path;
        temporary += "." + std::to_string(std::hash<std::string>{}(address) ^
                                          static_cast<std::size_t>(std::chrono::steady_clock::now()
                                                                        .time_since_epoch().count())) + ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            if (!file) return;
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            if (!file) throw std::runtime_error("write");
        }
        std::error_code error;
        fs::rename(temporary, path, error);
        if (error) fs::remove(temporary, error);
    }
    catch (const std::exception&)
    {
    }
}

void ForgetImage(const std::string& address)
{
    try
    {
        std::error_code error;
        fs::remove(Folder() / FileName(address), error);
    }
    catch (const std::exception&)
    {
    }
}

std::string ImageBytes(const std::string& address)
{
    // The white logo is built in.
    if (address == "lunaone:mark")
        return {reinterpret_cast<const char*>(kLunaOneMarkPng), sizeof kLunaOneMarkPng};
    if (!AllowedImageAddress(address)) return {};
    if (auto cached = CachedImage(address); !cached.empty()) return cached;
    try
    {
        const auto response = HttpClient {}.Get(address, "LunaONE", {}, 3, 8);
        if (response.status_code != 200 || response.body.empty() || response.body.size() > kLargestPicture) return {};
        KeepImage(address, response.body);
        return response.body;
    }
    catch (const std::exception&)
    {
        return {};
    }
}

} // namespace lunanx::ui
