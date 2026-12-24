// Names of the codes in QZSS L1S messages; the data is in l1s_tables.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>

namespace imdk::l1s {

struct Name {
    uint32_t code;
    const char* text;
};
struct WideName {
    uint64_t code;
    const char* text;
};

// Sorted by code. Codes without a name use the text of their leading digits
// (code / divisor), then `undefined`; %d in those stands for the code.
struct Table {
    const Name* rows;
    size_t count;
    const WideName* wide_rows;
    size_t wide_count;
    const Name* prefixes;
    size_t prefix_count;
    uint64_t divisor;
    const char* undefined;
};

extern const Table kReportClassification;
extern const Table kInformationType;
extern const Table kDisasterCategory;
extern const Table kLongPeriodLower;
extern const Table kLongPeriodUpper;
extern const Table kNotice;
extern const Table kEpicenter;
extern const Table kIntensityLower;
extern const Table kIntensityUpper;
extern const Table kEewRegion;
extern const Table kIntensity;
extern const Table kPrefecture;
extern const Table kNankaiSerial;
extern const Table kTsunamiWarning;
extern const Table kTsunamiHeight;
extern const Table kTsunamiRegion;
extern const Table kTsunamigenicEn;
extern const Table kPacificHeightEn;
extern const Table kCoastalRegionEn;
extern const Table kReportClassificationEn;
extern const Table kInformationTypeEn;
extern const Table kVolcanicWarning;
extern const Table kVolcano;
extern const Table kLocalGovernment;
extern const Table kAshFallType;
extern const Table kAshFallTime;
extern const Table kAshFallWarning;
extern const Table kWeatherState;
extern const Table kWeatherKind;
extern const Table kWeatherRegion;
extern const Table kFloodLevel;
extern const Table kFloodRegion;
extern const Table kMarineWarning;
extern const Table kMarineRegion;
extern const Table kTyphoonTimeType;
extern const Table kTyphoonScale;
extern const Table kTyphoonIntensity;
extern const Table kInstruction;
extern const Table kMunicipality;

}  // namespace imdk::l1s
