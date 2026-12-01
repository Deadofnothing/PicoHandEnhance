#pragma once

// Raw synchronized 4-camera + SLAM pose recording format (.qrec) for offline replay
// on both PICO 4 Pro HTA (quest_e2e_test --replay-qrec) and PC PyTorch (replay_qrec.py).

#include <cstdint>

#include "pico_handtracking_abi.h"

namespace qrec {

static constexpr char kMagic[4] = {'Q', 'R', 'E', 'C'};
static constexpr uint32_t kVersion = 1;
static constexpr uint32_t kMaxFramesDefault = 3600; // 120 s @ 30 Hz / 60 s @ 60 Hz safety cap per clip

#pragma pack(push, 1)
struct FileHeader {
    char     magic[4] = {'Q', 'R', 'E', 'C'};
    uint32_t version = kVersion;
    uint32_t width = pvr::kCameraWidth;
    uint32_t height = pvr::kCameraHeight;
    uint32_t num_cams = pvr::kCameraCount;
    uint32_t algo_result_size = sizeof(algo_result_t);
    uint32_t six_dof_size = sizeof(six_dof_t);
    uint32_t frame_hdr_size = 0; // filled with sizeof(FrameHeader)
    uint32_t reserved[8] = {};
};

struct FrameHeader {
    uint64_t      frame_idx = 0;
    int64_t       qtime = 0;
    int64_t       frame_num = 0;
    uint32_t      cam_ids[4] = {0, 1, 2, 3};
    algo_result_t prev_pose{};
    algo_result_t next_pose{};
    six_dof_t     pose_offset{};
};
#pragma pack(pop)

static_assert(sizeof(FileHeader) == 64, "qrec::FileHeader must be 64 bytes");

} // namespace qrec
