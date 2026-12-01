#ifndef QHTA_FORMAT_H_
#define QHTA_FORMAT_H_

#include <stdint.h>

/*
 * Zero-dependency binary container format (.qhta) for Quest 2 v2.10.0 HTA subgraphs.
 * Little-endian, fixed-size POD records followed by a contiguous const payload blob.
 *
 * File layout:
 *   [QhtaHeader]
 *   [QhtaIoTensorDesc * num_inputs]
 *   [QhtaIoTensorDesc * num_outputs]
 *   [QhtaConstNodeDesc * num_const_nodes]
 *   [QhtaOpNodeHeader + QhtaInputRef[num_inputs] + QhtaOutputDesc[num_outputs]] * num_op_nodes
 *   [uint8_t payload_blob[payload_size]]
 */

#define QHTA_MAGIC 0x41544851u /* "QHTA" little-endian */
#define QHTA_VERSION 1u

#pragma pack(push, 1)

typedef struct QhtaHeader {
    uint32_t magic;
    uint32_t version;
    char     name[64];
    uint32_t num_inputs;
    uint32_t num_outputs;
    uint32_t num_const_nodes;
    uint32_t num_op_nodes;
    uint32_t payload_offset;
    uint32_t payload_size;
    uint32_t flags;
    uint32_t reserved;
} QhtaHeader;

typedef struct QhtaIoTensorDesc {
    uint32_t shape[4];     /* NHWC [N, H, W, C] as expected/produced by HTA subgraph */
    uint32_t elem_size;    /* bytes per element (1 for uint8) */
    int32_t  zero_point;   /* outer quant/dequant zero_point (if has_outer_quant != 0) */
    float    scale;        /* outer quant/dequant scale */
    float    qmin;         /* HTA subgraph min (if known) */
    float    qmax;         /* HTA subgraph max (if known) */
    uint32_t outer_is_nchw;/* 1 if outer BoltNN graph transposes between NCHW and NHWC */
    uint32_t has_outer_quant;
} QhtaIoTensorDesc;

typedef struct QhtaConstNodeDesc {
    uint32_t node_id;
    uint32_t shape[4];     /* already padded to 4D via Meta's exact rule */
    uint32_t data_offset;  /* offset within payload_blob */
    uint32_t data_len;     /* byte length (0 for shape-only stride/window consts) */
} QhtaConstNodeDesc;

typedef struct QhtaOpNodeHeader {
    uint32_t node_id;
    uint32_t op_id;        /* exact integer opcode from hta_hexagon_nn_op_names */
    uint32_t padding;      /* exact hta_nn_padding_type (0, 1, 2, 5) */
    uint32_t num_inputs;
    uint32_t num_outputs;
} QhtaOpNodeHeader;

typedef struct QhtaInputRef {
    uint32_t src_id;
    uint32_t output_idx;
} QhtaInputRef;

typedef struct QhtaOutputDesc {
    uint32_t rank;         /* normalized to 4 */
    uint32_t shape[4];     /* max_sizes[0..3] */
    uint32_t elem_size;
} QhtaOutputDesc;

#pragma pack(pop)

#endif /* QHTA_FORMAT_H_ */
