// Minimal ESP-IDF UART driver API for native tests (kline_tester).
// uart_set_line_inverse() records the mask per port in mock_uart_inverse[]
// (tests check TX, not RX, is inverted); uart_set_baudrate() records the
// speed in mock_uart_baud[].
// Constant values match esp32s3-libs 3.3.12 hal/uart_types.h.
#pragma once
#include <stdint.h>

typedef int uart_port_t;
#ifndef UART_NUM_0
#define UART_NUM_0 0
#define UART_NUM_1 1
#define UART_NUM_2 2
#endif

typedef enum {
  UART_SIGNAL_INV_DISABLE = 0,
  UART_SIGNAL_IRDA_TX_INV = (0x1 << 0),
  UART_SIGNAL_IRDA_RX_INV = (0x1 << 1),
  UART_SIGNAL_RXD_INV = (0x1 << 2),
  UART_SIGNAL_CTS_INV = (0x1 << 3),
  UART_SIGNAL_DSR_INV = (0x1 << 4),
  UART_SIGNAL_TXD_INV = (0x1 << 5),
  UART_SIGNAL_RTS_INV = (0x1 << 6),
  UART_SIGNAL_DTR_INV = (0x1 << 7),
} uart_signal_inv_t;

inline uint32_t mock_uart_inverse[3] = {0, 0, 0};
inline int mock_uart_inverse_calls = 0;

inline int uart_set_line_inverse(uart_port_t uart_num, uint32_t inverse_mask) {
  if (uart_num < 0 || uart_num > 2) return -1;
  mock_uart_inverse[uart_num] = inverse_mask;
  mock_uart_inverse_calls++;
  return 0;  // ESP_OK
}

inline uint32_t mock_uart_baud[3] = {0, 0, 0};
inline int mock_uart_baud_calls = 0;

inline int uart_set_baudrate(uart_port_t uart_num, uint32_t baudrate) {
  if (uart_num < 0 || uart_num > 2) return -1;
  mock_uart_baud[uart_num] = baudrate;
  mock_uart_baud_calls++;
  return 0;  // ESP_OK
}
