/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_TEST_CUSTOM_NODE_API_H
#define ODX_TEST_CUSTOM_NODE_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#if defined(ODX_CUSTOM_NODE_EXPORTS)
#define ODX_CUSTOM_NODE_API __declspec(dllexport)
#else
#define ODX_CUSTOM_NODE_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define ODX_CUSTOM_NODE_API __attribute__((visibility("default")))
#else
#define ODX_CUSTOM_NODE_API
#endif

typedef size_t (*odx_test_pipe_tx_fn_t)(void *ctx, const uint8_t *data, size_t len);

typedef struct odx_test_custom_node odx_test_custom_node_t;

ODX_CUSTOM_NODE_API odx_test_custom_node_t *odx_test_custom_node_create(odx_test_pipe_tx_fn_t pipe_tx, void *pipe_ctx,
                                                                        const char *param_name, uint32_t init_param_val,
                                                                        const char *cmd_name, const char *stream_name);
ODX_CUSTOM_NODE_API void odx_test_custom_node_destroy(odx_test_custom_node_t *node);
ODX_CUSTOM_NODE_API int32_t odx_test_custom_node_push_stream(odx_test_custom_node_t *node, uint32_t val,
                                                             uint32_t tick_ms);
ODX_CUSTOM_NODE_API void odx_test_custom_node_feed_pipe(odx_test_custom_node_t *node, const uint8_t *data, size_t len);
ODX_CUSTOM_NODE_API void odx_test_custom_node_poll(odx_test_custom_node_t *node, uint32_t now_ms);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_frame_size(void);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_name_max(void);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_default_req_timeout_ms(void);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_default_dgram_ttl_ms(void);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_param_val(const odx_test_custom_node_t *node);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_cmd_calls(const odx_test_custom_node_t *node);
ODX_CUSTOM_NODE_API int64_t odx_test_custom_node_cmd_last_arg(const odx_test_custom_node_t *node);
ODX_CUSTOM_NODE_API uint32_t odx_test_custom_node_crc_val(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ODX_TEST_CUSTOM_NODE_API_H */
