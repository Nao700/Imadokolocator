// Makes data in the format of spots.bin on the device itself, from the lists
// that POTA and SOTA publish. The apps download those.
#pragma once

#include <string>

#include "imdk/source.h"
#include "imdk/spots.h"

namespace imdk {

constexpr const char* kPotaListUrl = "https://pota.app/all_parks_ext.csv";
constexpr const char* kSotaListUrl = "https://storage.sota.org.uk/summitslist.csv";

// The spots of a list in and around Japan. Same result as tools/data/build_data.py.
// today: like 20261223; summits that are not valid on that day are left out.
// Empty when the text is not such a list, or has no spots there.
std::string spots_from_csv(const std::string& csv, SpotType type, int today);

// One spots.bin out of the one that comes with the app and the downloaded ones.
// A downloaded list takes the place of the same kind in `base`. Any of them can
// be null or unusable; the result is empty when nothing is left.
std::string merge_spots(ByteSource* base, ByteSource* pota, ByteSource* sota);

// The number of spots of this kind, 0 when it is not a spots.bin.
uint32_t count_spots(ByteSource& src, SpotType type);

}  // namespace imdk
