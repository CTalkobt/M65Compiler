#pragma once
#include "DiskImage.hpp"

// D80: CBM 8050 disk image — 77 tracks, 2083 sectors, 533,248 bytes
// D82: CBM 8250 disk image — 154 tracks (double-sided 8050), 4166 sectors, 1,066,496 bytes
//
// Track zones: 1-39 = 29 sectors, 40-53 = 27, 54-64 = 25, 65-77 = 23
// D82: side 2 is tracks 78-154, with the same zones as tracks 1-77
// BAM on track 38: 38/0 (tracks 1-50), 38/3 (51-77; D82: 51-100), and on a
// D82 38/6 (101-150), 38/9 (151-154); the header 39/0 links to 38/0, each
// BAM sector to the next, the last one to the directory 39/1 (layout:
// https://ist.uwaterloo.ca/~schepers/formats/D80-D82.TXT)
// The directory is on track 39 and always starts at 39/1

class D80Image : public DiskImage {
public:
    // the BAM sectors: 38/0, 38/3 (D80), and 38/6, 38/9 (D82)
    std::vector<TrackSector> systemSectors() const override {
        if (tracks_ > 77) return {{38, 0}, {38, 3}, {38, 6}, {38, 9}};
        return {{38, 0}, {38, 3}};
    }
    void format(const std::string& diskName = "", const std::string& diskId = "CC") override;

    std::vector<FileInfo> listFiles() const override;
    bool addFile(const std::string& name, CbmFileType type,
                 const std::vector<uint8_t>& data) override;
    bool removeFile(const std::string& name) override;
    std::vector<uint8_t> readFile(const std::string& name) const override;
    bool fileExists(const std::string& name) const override;

    DiskFormat diskFormat() const override { return DiskFormat::D64; } // closest
    std::string diskName() const override;
    std::string diskId() const override;
    bool setDiskName(const std::string& name) override;
    bool setDiskId(const std::string& id) override;
    int totalTracks() const override { return tracks_; }
    int sectorsOnTrack(int track) const override;
    int totalSectors() const override;
    int freeSectors() const override;

    static int sectorsForTrack8050(int track);
    TrackSector firstDirectorySector() const override { return {39, 1}; }

protected:
    int tracks_ = 77; // 77 for D80, 154 for D82

    int sectorOffset(int track, int sector) const override;
    bool allocateSector(int track, int sector) override;
    bool freeSector(int track, int sector) override;
    bool isSectorFree(int track, int sector) const override;
    TrackSector allocateNextFree(int nearTrack = -1) override;
    // the --dir-sectors record (#1082): 39/0 $04-$05 (the header's unused bytes, D80-D82.TXT)
    bool dirReserveLocation(TrackSector& ts, int& offset) const override { ts = {39, 0}; offset = 0x04; return true; }
    int directoryTrack() const override { return 39; }

private:
    static constexpr int BAM_TRACK = 38;
    static constexpr int DIR_TRACK = 39;

    // BAM helpers
    int bamSectorForTrack(int track) const;
    int bamOffsetForTrack(int track) const;
};

// D82 is double-sided D80 (154 tracks)
class D82Image : public D80Image {
public:
    // DOS 2.7 (8250) REL files have a super side sector, as the 1581 (VICE)
    bool superSideSectors() const override { return true; }
    D82Image() { tracks_ = 154; }
};
