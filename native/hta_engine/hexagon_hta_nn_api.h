#ifndef HEXAGON_HTA_NN_API_H_
#define HEXAGON_HTA_NN_API_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Reverse-engineered C ABI for Qualcomm / PICO 4 Pro
 * /vendor/lib64/libhta_hexagon_runtime.so (version 0x00020100 / API 29, aarch64)
 *
 * Every struct layout, enum value, and prototype below was verified directly
 * against the ARM64 disassembly of libhta_hexagon_runtime.so and its caller
 * in Meta Quest 2 v2.10.0 libtrackingengines.so.
 */

typedef int32_t hexagon_nn_nn_id;

/*
 * Padding modes (verified via get_aix_padding @ 0x15a8e0, handle_padding @ 0x15a790,
 * and libtrackingengines.so parser @ 0x8005a4..0x800610).
 * Note: values 3 and 4 return error code 5 in get_aix_padding.
 */
typedef enum hta_nn_padding_type {
    HTA_NN_PAD_NA         = 0,
    HTA_NN_PAD_SAME       = 1,
    HTA_NN_PAD_VALID      = 2,
    HTA_NN_PAD_SAME_CAFFE = 5,
} hta_nn_padding_type;

/*
 * Config IDs for hexagon_hta_nn_set_config_params (verified via do_config
 * jump table @ 0x15eb2c / 0xcd1b2 and libtrackingengines.so @ 0x82e4b8..0x82e640).
 */
typedef enum hta_nn_config_id {
    HTA_NN_CONFIG_CREATE_STATIC_NODES      = 0,  /* no payload; runtime malloc+memcpy's const/node buffers */
    HTA_NN_CONFIG_PREALLOC_BUF_GROUP_COUNT = 1,  /* int32_t (len=4); preallocate N ION I/O buffer groups */
    HTA_NN_CONFIG_CDSP_FLAGS               = 2,  /* uint32_t (len=4); CDSP flags */
    HTA_NN_CONFIG_ENABLE_COMPRESSION       = 3,  /* int32_t (len=4); enable weight compression */
    HTA_NN_CONFIG_POWER_LEVEL              = 4,  /* int32_t (len=4); see hta_nn_power_level */
    HTA_NN_CONFIG_DCVS                     = 5,  /* int32_t (len=4); initial DCVS param */
    HTA_NN_CONFIG_API_LOG                  = 6,  /* void* fn ptr (len=8); pass id=0 */
    HTA_NN_CONFIG_LOG_CALLBACK_7           = 7,  /* void* fn ptr (len=8); graph log callback */
    HTA_NN_CONFIG_LOG_CALLBACK_8           = 8,  /* void* fn ptr (len=8); graph log callback */
    HTA_NN_CONFIG_SIGNED_PD_OVERRIDE       = 9,  /* int32_t (len=4); override to SIGNED PD */
    HTA_NN_CONFIG_DISABLE_X_TILING         = 10, /* no payload; disable x-tiling */
    HTA_NN_CONFIG_CDSP_EXTRA               = 11, /* uint32_t (len=4) */
} hta_nn_config_id;

/*
 * Power levels passed with HTA_NN_CONFIG_POWER_LEVEL (4).
 * Verified via hta_controller_set_power_param @ 0x319980 (table @ 0xcf460):
 *   input -> CDSP level: [0]=1, [1]=3, [2]=4, [3]=4, [4]=2, [5]=2, [6]=1, [7]=1
 *   where CDSP level 1 = TURBO_PLUS (fastest), 2 = TURBO, 3 = NOMINAL, 4 = SVS.
 */
typedef enum hta_nn_power_level {
    HTA_NN_POWER_TURBO_PLUS = 0,
    HTA_NN_POWER_NOMINAL    = 1,
    HTA_NN_POWER_SVS        = 2,
    HTA_NN_POWER_SVS_ALT    = 3,
    HTA_NN_POWER_TURBO      = 4,
    HTA_NN_POWER_TURBO_ALT  = 5,
    HTA_NN_POWER_BURST      = 6,
    HTA_NN_POWER_BURST_ALT  = 7,
} hta_nn_power_level;

/*
 * Selected HTA opcodes from hta_hexagon_nn_op_names @ 0x384218 (417 entries).
 */
typedef enum hta_nn_op_type {
    HTA_OP_INPUT                            = 0,
    HTA_OP_OUTPUT                           = 1,
    HTA_OP_Nop                              = 2,
    HTA_OP_Const                            = 3,
    HTA_OP_QuantizedRelu_8                  = 21,
    HTA_OP_QuantizedMaxPool_8               = 25,
    HTA_OP_QuantizedAvgPool_8               = 27,
    HTA_OP_QuantizedConcat_8                = 31,
    HTA_OP_Quantize                         = 39,
    HTA_OP_Dequantize                       = 41,
    HTA_OP_QuantizedSigmoid_8               = 115,
    HTA_OP_QuantizedAdd_8p8to8              = 140,
    HTA_OP_Supernode_8x8p32to8              = 180,
    HTA_OP_DepthwiseSupernode_8x8p32to8     = 181,
    HTA_OP_QuantizedMul_8x8to8              = 302,
    HTA_OP_QuantizedTransposeConv2d_8x8p32to8 = 399,
} hta_nn_op_type;

/*
 * Node input reference (8 bytes).
 * Verified via do_append_node @ 0x15ff64 (num_inputs << 3) and
 * hexagon_hta_nn_append_node log loop @ 0x161a84.
 */
typedef struct hexagon_nn_input {
    uint32_t src_id;     /* +0x00 */
    uint32_t output_idx; /* +0x04 */
} hexagon_nn_input;

/*
 * Node output tensor descriptor (48 bytes = 0x30).
 * Verified via do_append_node @ 0x15ff6c (num_outputs * 0x30),
 * hexagon_hta_nn_append_node log loop @ 0x161afc..0x161b58, and
 * libtrackingengines.so builder @ 0x82ef6c..0x82ef90.
 */
typedef struct hexagon_nn_output {
    uint32_t rank;         /* +0x00 (Meta normalizes <=4D tensors to rank=4) */
    uint32_t max_sizes[8]; /* +0x04..+0x23 (padded to 4 dims, [4..7] = 0) */
    uint32_t elementsize;  /* +0x24 (bytes per element: 1 for uint8, 4 for f32/i32) */
    int32_t  zero_offset;  /* +0x28 (0) */
    float    stepsize;     /* +0x2c (0.0f) */
} hexagon_nn_output;

/*
 * Runtime I/O tensor descriptor for hexagon_hta_nn_execute_new (40 bytes = 0x28).
 * Verified via hexagon_hta_nn_execute @ 0x162704..0x16277c,
 * hexagon_hta_nn_execute_new stride @ 0x162ac8 / 0x162c90 (0x28), and
 * do_execute validation @ 0x15cbc8..0x15cf00.
 */
typedef struct hexagon_nn_tensordef {
    uint32_t       batches;        /* +0x00 */
    uint32_t       height;         /* +0x04 */
    uint32_t       width;          /* +0x08 */
    uint32_t       depth;          /* +0x0c */
    unsigned char *data;           /* +0x10 (normal CPU pointer; runtime manages ION internally) */
    int32_t        dataLen;        /* +0x18 (buffer capacity in bytes) */
    uint32_t       data_valid_len; /* +0x1c (valid bytes in/out; must be <= dataLen) */
    uint32_t       unused;         /* +0x20 (set to 0; 4B tail padding on aarch64 -> 40 bytes) */
} hexagon_nn_tensordef;

#if defined(__cplusplus)
static_assert(sizeof(hexagon_nn_input) == 8, "hexagon_nn_input must be 8 bytes");
static_assert(sizeof(hexagon_nn_output) == 48, "hexagon_nn_output must be 48 bytes");
static_assert(sizeof(hexagon_nn_tensordef) == 40, "hexagon_nn_tensordef must be 40 bytes");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(hexagon_nn_input) == 8, "hexagon_nn_input must be 8 bytes");
_Static_assert(sizeof(hexagon_nn_output) == 48, "hexagon_nn_output must be 48 bytes");
_Static_assert(sizeof(hexagon_nn_tensordef) == 40, "hexagon_nn_tensordef must be 40 bytes");
#endif

/*
 * Exported C API function pointer types from libhta_hexagon_runtime.so.
 */
typedef int (*pfn_hexagon_hta_nn_version)(int *ver);
typedef int (*pfn_hexagon_hta_nn_config)(void);
typedef int (*pfn_hexagon_hta_nn_set_debug_level)(hexagon_nn_nn_id id, int level);
typedef int (*pfn_hexagon_hta_nn_set_config_params)(
    hexagon_nn_nn_id id, int config_id, const void *param, uint32_t param_len);
typedef int (*pfn_hexagon_hta_nn_init)(hexagon_nn_nn_id *id);
typedef int (*pfn_hexagon_hta_nn_append_const_node)(
    hexagon_nn_nn_id id,
    uint32_t node_id,
    uint32_t batches,
    uint32_t height,
    uint32_t width,
    uint32_t depth,
    const uint8_t *data,
    uint32_t data_len);
typedef int (*pfn_hexagon_hta_nn_append_empty_const_node)(
    hexagon_nn_nn_id id,
    uint32_t node_id,
    uint32_t batches,
    uint32_t height,
    uint32_t width,
    uint32_t depth,
    uint32_t data_len);
typedef int (*pfn_hexagon_hta_nn_populate_const_node)(
    hexagon_nn_nn_id id,
    uint32_t node_id,
    const uint8_t *data,
    uint32_t data_len,
    uint32_t target_offset);
typedef int (*pfn_hexagon_hta_nn_append_node)(
    hexagon_nn_nn_id id,
    uint32_t node_id,
    uint32_t operation,
    uint32_t padding,
    const hexagon_nn_input *inputs,
    uint32_t num_inputs,
    const hexagon_nn_output *outputs,
    uint32_t num_outputs);
typedef int (*pfn_hexagon_hta_nn_prepare)(hexagon_nn_nn_id id);
typedef int (*pfn_hexagon_hta_nn_execute)(
    hexagon_nn_nn_id id,
    uint32_t batches_in,
    uint32_t height_in,
    uint32_t width_in,
    uint32_t depth_in,
    const uint8_t *data_in,
    uint32_t data_len_in,
    uint32_t *batches_out,
    uint32_t *height_out,
    uint32_t *width_out,
    uint32_t *depth_out,
    uint8_t *data_out,
    uint32_t data_len_out,
    uint32_t *data_valid_len_out);
typedef int (*pfn_hexagon_hta_nn_execute_new)(
    hexagon_nn_nn_id id,
    const hexagon_nn_tensordef *inputs,
    uint32_t n_inputs,
    hexagon_nn_tensordef *outputs,
    uint32_t n_outputs);
typedef int (*pfn_hexagon_hta_nn_serialize_size)(hexagon_nn_nn_id id, uint32_t *size);
typedef int (*pfn_hexagon_hta_nn_serialize)(
    hexagon_nn_nn_id id, uint8_t *buf, uint32_t buf_len);
typedef int (*pfn_hexagon_hta_nn_deserialize)(
    const uint8_t *buf, uint32_t buf_len, hexagon_nn_nn_id *id);
typedef int (*pfn_hexagon_hta_nn_get_num_nodes_in_graph)(
    hexagon_nn_nn_id id, uint32_t *num_nodes);
typedef int (*pfn_hexagon_hta_nn_teardown)(hexagon_nn_nn_id id);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HEXAGON_HTA_NN_API_H_ */
