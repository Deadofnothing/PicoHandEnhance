#pragma once

// Zero-dependency loader for packed Quest 2 v2.10.0 CPU runtime weights (`quest_dpe30_cpu.qbin`).
// Binary format defined in tools/quest_native/pack_quest_runtime_assets.py:
//   Header (12 B): magic[4]="QBIN", version(u32)=1, count(u32)
//   Directory (count * 60 B): name[32], ndim(u32), shape[4](u32), offset(u32), nbytes(u32)
//   Payload: 16-byte aligned contiguous little-endian float32 arrays

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

struct QbinTensorView {
    const float* data = nullptr;
    uint32_t     ndim = 0;
    uint32_t     shape[4] = {1, 1, 1, 1};
    size_t       numel = 0;
};

class QbinArchive {
public:
    bool load(const std::string& path, std::string* err = nullptr) {
        tensors_.clear();
        storage_.clear();

        std::ifstream ifs(path, std::ios::binary | std::ios::ate);
        if (!ifs.is_open()) {
            if (err) *err = "Failed to open qbin: " + path;
            return false;
        }
        const std::streamsize file_size = ifs.tellg();
        if (file_size < 12) {
            if (err) *err = "QBIN file too small: " + path;
            return false;
        }
        ifs.seekg(0, std::ios::beg);

        const size_t n_bytes = static_cast<size_t>(file_size);
        // Store in float vector so payload pointers are strictly float-aligned with zero UB.
        storage_.resize((n_bytes + sizeof(float) - 1) / sizeof(float), 0.0f);
        if (!ifs.read(reinterpret_cast<char*>(storage_.data()), file_size)) {
            if (err) *err = "Failed to read qbin: " + path;
            return false;
        }

        const uint8_t* raw = reinterpret_cast<const uint8_t*>(storage_.data());
        if (std::memcmp(raw, "QBIN", 4) != 0) {
            if (err) *err = "Invalid QBIN magic in " + path;
            return false;
        }

        uint32_t version = 0;
        uint32_t count = 0;
        std::memcpy(&version, raw + 4, 4);
        std::memcpy(&count, raw + 8, 4);
        if (version != 1u) {
            if (err) *err = "Unsupported QBIN version " + std::to_string(version);
            return false;
        }

        constexpr size_t kEntrySize = 60;
        const size_t dir_end = 12 + static_cast<size_t>(count) * kEntrySize;
        if (dir_end > n_bytes) {
            if (err) *err = "QBIN directory truncated";
            return false;
        }

        tensors_.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* e = raw + 12 + static_cast<size_t>(i) * kEntrySize;
            char name_buf[33];
            std::memcpy(name_buf, e, 32);
            name_buf[32] = '\0';

            uint32_t ndim = 0;
            uint32_t shape[4] = {1, 1, 1, 1};
            uint32_t offset = 0;
            uint32_t nbytes = 0;
            std::memcpy(&ndim, e + 32, 4);
            std::memcpy(shape, e + 36, 16);
            std::memcpy(&offset, e + 52, 4);
            std::memcpy(&nbytes, e + 56, 4);

            if (ndim == 0u || ndim > 4u) {
                if (err) *err = std::string("Invalid tensor ndim in QBIN: ") + name_buf;
                return false;
            }
            if ((offset & 3u) != 0u || (nbytes & 3u) != 0u ||
                static_cast<size_t>(offset) + static_cast<size_t>(nbytes) > n_bytes) {
                if (err) *err = std::string("Invalid tensor slice in QBIN: ") + name_buf;
                return false;
            }

            const size_t numel = nbytes / sizeof(float);
            uint64_t prod = 1u;
            for (uint32_t d = 0; d < ndim; ++d) {
                if (shape[d] == 0u || prod > (UINT64_MAX / shape[d])) {
                    if (err) *err = std::string("Invalid tensor shape in QBIN: ") + name_buf;
                    return false;
                }
                prod *= shape[d];
            }
            if (prod != static_cast<uint64_t>(numel)) {
                if (err) {
                    *err = std::string("QBIN tensor shape product mismatch for ") + name_buf +
                           ": prod=" + std::to_string(prod) + " vs numel=" + std::to_string(numel);
                }
                return false;
            }

            QbinTensorView view;
            view.data = storage_.data() + (offset / sizeof(float));
            view.ndim = ndim;
            for (int d = 0; d < 4; ++d) view.shape[d] = shape[d];
            view.numel = numel;
            tensors_[std::string(name_buf)] = view;
        }
        return true;
    }

    const QbinTensorView* find(const std::string& name) const {
        auto it = tensors_.find(name);
        return it == tensors_.end() ? nullptr : &it->second;
    }

    const QbinTensorView* require(const std::string& name, size_t expected_numel, std::string* err) const {
        const QbinTensorView* v = find(name);
        if (!v) {
            if (err) *err = "Missing required QBIN tensor: " + name;
            return nullptr;
        }
        if (expected_numel > 0 && v->numel != expected_numel) {
            if (err) {
                *err = "QBIN tensor " + name + " numel mismatch: got " +
                       std::to_string(v->numel) + ", expected " + std::to_string(expected_numel);
            }
            return nullptr;
        }
        return v;
    }

    size_t size() const { return tensors_.size(); }

private:
    std::vector<float> storage_;
    std::unordered_map<std::string, QbinTensorView> tensors_;
};
