// SPDX-License-Identifier: GPL-3.0-only
// Covers and backdrops kept on disk, in the data folder's cache/artwork, so
// that the next launch paints the library without downloading it again (an
// idea of DarkevilPT's LunaONE fork). The oldest pictures go once the folder
// passes 160 MB or 1500 files.
#pragma once

#include <string>

namespace lunanx::ui
{

// The bytes of a picture from Amazon's image hosts: from the cache when it
// holds them, otherwise downloaded and kept. Empty when neither works.
std::string ImageBytes(const std::string& address);

// The cached bytes only, or nothing; and keeping bytes downloaded elsewhere.
std::string CachedImage(const std::string& address);
void KeepImage(const std::string& address, const std::string& bytes);

// Bytes that did not decode: out of the cache.
void ForgetImage(const std::string& address);

// Amazon's image hosts, over HTTPS: the only addresses fetched.
bool AllowedImageAddress(const std::string& address);

} // namespace lunanx::ui
