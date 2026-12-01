#ifndef HTA_ENGINE_H_
#define HTA_ENGINE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "hexagon_hta_nn_api.h"
#include "qhta_format.h"

struct HtaRuntimeConfig {
    std::string lib_path = "/vendor/lib64/libhta_hexagon_runtime.so";
    std::string cache_path;              /* writable .htacache path for serialize/deserialize */
    std::string fallback_cache_path;     /* optional read-only pre-warmed .htacache fallback (e.g., model_dir) */
    int         cache_dir_fd = -1;       /* optional pre-validated directory fd for fd-relative cache I/O */
    std::string cache_filename;          /* basename inside cache_dir_fd */
    int         fallback_cache_dir_fd = -1; /* optional pre-validated read-only fallback directory fd */
    std::string fallback_cache_filename; /* basename inside fallback_cache_dir_fd */
    int32_t     power_level = HTA_NN_POWER_TURBO_PLUS;
    int32_t     prealloc_buf_groups = 1;
    int32_t     debug_level = 0;
    bool        use_static_nodes = false;
};

struct HtaLoadStats {
    int32_t  runtime_version = 0;
    bool     loaded_from_cache = false;
    bool     saved_cache = false;
    double   dlopen_ms = 0.0;
    double   build_ms = 0.0;
    double   prepare_or_deserialize_ms = 0.0;
    double   serialize_ms = 0.0;
    uint32_t serialized_bytes = 0;
};

class HtaEngine {
public:
    HtaEngine() = default;
    ~HtaEngine();

    HtaEngine(const HtaEngine &) = delete;
    HtaEngine &operator=(const HtaEngine &) = delete;

    bool load(const std::string &qhta_path,
              const HtaRuntimeConfig &cfg,
              HtaLoadStats *stats = nullptr,
              std::string *err = nullptr);

    void teardown();

    /*
     * Execute inference via hexagon_hta_nn_execute_new.
     * - inputs.size() must equal num_inputs()
     * - outputs is resized to num_outputs(); each buffer is filled with raw bytes
     * - batch_override == 0 uses the model's native batch size from .qhta
     */
    bool execute(const std::vector<const uint8_t *> &inputs,
                 const std::vector<uint32_t> &input_bytes,
                 std::vector<std::vector<uint8_t>> &outputs,
                 uint32_t batch_override = 0,
                 std::string *err = nullptr) const;

    const std::string &model_name() const { return model_name_; }
    const std::vector<QhtaIoTensorDesc> &input_descs() const { return input_descs_; }
    const std::vector<QhtaIoTensorDesc> &output_descs() const { return output_descs_; }
    uint32_t num_inputs() const { return static_cast<uint32_t>(input_descs_.size()); }
    uint32_t num_outputs() const { return static_cast<uint32_t>(output_descs_.size()); }
    bool is_ready() const { return ready_; }

    static uint32_t tensor_byte_size(const QhtaIoTensorDesc &desc, uint32_t batch_override = 0);
    static bool checked_tensor_byte_size(const QhtaIoTensorDesc &desc, uint32_t batch_override, uint32_t &out_bytes);

private:
    struct LoadedApi {
        void *handle = nullptr;
        pfn_hexagon_hta_nn_version              version = nullptr;
        pfn_hexagon_hta_nn_config               config = nullptr;
        pfn_hexagon_hta_nn_set_debug_level      set_debug_level = nullptr;
        pfn_hexagon_hta_nn_set_config_params    set_config_params = nullptr;
        pfn_hexagon_hta_nn_init                 init = nullptr;
        pfn_hexagon_hta_nn_append_const_node    append_const_node = nullptr;
        pfn_hexagon_hta_nn_append_node          append_node = nullptr;
        pfn_hexagon_hta_nn_prepare              prepare = nullptr;
        pfn_hexagon_hta_nn_execute              execute = nullptr;
        pfn_hexagon_hta_nn_execute_new          execute_new = nullptr;
        pfn_hexagon_hta_nn_serialize_size       serialize_size = nullptr;
        pfn_hexagon_hta_nn_serialize            serialize = nullptr;
        pfn_hexagon_hta_nn_deserialize          deserialize = nullptr;
        pfn_hexagon_hta_nn_get_num_nodes_in_graph get_num_nodes_in_graph = nullptr;
        pfn_hexagon_hta_nn_teardown             teardown = nullptr;
    };

    bool load_symbols(const std::string &lib_path, std::string *err);
    bool parse_qhta(const std::string &qhta_path,
                    std::vector<QhtaConstNodeDesc> &consts,
                    std::vector<QhtaOpNodeHeader> &op_headers,
                    std::vector<std::vector<hexagon_nn_input>> &op_inputs,
                    std::vector<std::vector<hexagon_nn_output>> &op_outputs,
                    std::vector<uint8_t> &payload,
                    std::string *err);

    LoadedApi api_{};
    int32_t runtime_version_ = 0;
    hexagon_nn_nn_id graph_id_ = -1;
    bool ready_ = false;
    std::string model_name_;
    uint64_t qhta_size_ = 0;
    uint64_t qhta_hash_ = 0;
    std::vector<QhtaIoTensorDesc> input_descs_;
    std::vector<QhtaIoTensorDesc> output_descs_;
};

#endif /* HTA_ENGINE_H_ */
