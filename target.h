#pragma once

typedef struct {
  struct tcp_pcb* server_pcb;
  struct tcp_pcb* client_pcb;
  uint8_t         recv_buffer[BUF_SIZE];
  uint16_t        recv_len; /* Received, valid bytes in recv_buffer */
} tcp_context_t;

typedef struct {
  uint8_t  buffer[BUF_SIZE];
  uint8_t* parser;
} stdio_context_t;

typedef struct {
  struct tcp_pcb* backend_pcb;
  char            backend_buf[128];
  uint16_t        backend_len;
  bool            backend_busy;
} backend_context_t;

typedef struct {
  absolute_time_t   update_deadline;
  tcp_context_t     tcp;
  stdio_context_t   stdio;
  backend_context_t backend;
  uint8_t           log_bits;
  bool              fire;
} furnace_context_t;


