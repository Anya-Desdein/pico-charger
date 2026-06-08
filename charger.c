#include <time.h>
#include <stdlib.h>
#include <string.h>

#include "pico/bootrom.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/ip_addr.h"

#include "logger.h"

#include "common.h"

#define TCP_PORT        4242
#define DEBUG_printf    printf


/* GPIO for enabling and disabling heating of the furnace. */
#define FURNACE_FIRE_PIN CONFIG_FURNACE_FIRE_PIN

#include "target.h"

int
max318xx_init(void);

static err_t
tcp_server_close(furnace_context_t* ctx)
{
  err_t err = ERR_OK;

  if (ctx->tcp.client_pcb != NULL) {
    tcp_arg(ctx->tcp.client_pcb, NULL);
    tcp_recv(ctx->tcp.client_pcb, NULL);
    tcp_err(ctx->tcp.client_pcb, NULL);
    err = tcp_close(ctx->tcp.client_pcb);

    if (err != ERR_OK) {
      log_stdout_server(ctx->log_bits, "close failed %d, calling abort\n", err);
      tcp_abort(ctx->tcp.client_pcb);
      err = ERR_ABRT;
    }

    ctx->tcp.client_pcb = NULL;
  }

  if (ctx->tcp.server_pcb) {
    tcp_arg(ctx->tcp.server_pcb, NULL);
    tcp_close(ctx->tcp.server_pcb);
    ctx->tcp.server_pcb = NULL;
  }

  return err;
}

static err_t
tcp_server_send_data(furnace_context_t* ctx,
                     struct tcp_pcb*    tpcb,
                     const uint8_t*     data,
                     u16_t              size)
{
  return tcp_write(tpcb, data, size, TCP_WRITE_FLAG_COPY);
}

static void
tcp_server_recv_(furnace_context_t *ctx, struct tcp_pcb* tpcb, struct pbuf* p)
{
  log_stdout_server(ctx->log_bits, "tcp_server_recv %d\n", p->tot_len);

  if (p->tot_len == 0)
    return;

  /*
   * Receive the buffer
   *
   * TODO: We should probably call pbuf_copy_partial in a loop
   *       to make sure we receive everything.
   */
  const uint16_t buffer_left = BUF_SIZE;
  ctx->tcp.recv_len =
    pbuf_copy_partial(p, ctx->tcp.recv_buffer, p->tot_len > buffer_left ? buffer_left : p->tot_len, 0);
  tcp_recved(tpcb, p->tot_len);
}

static void
command_handler(furnace_context_t* ctx, uint8_t* buffer, void (*feedback)(const char*, const size_t))
{
  unsigned arg;
  char     str_arg[BUF_SIZE];

  if (buffer[0] == '\n') return;

  if (memcmp(buffer, "reboot", 6) == 0) {
    reset_usb_boot(0,0);
  } else if (strncmp(buffer, "fire\n", 4) == 0) {
      char msg[16];
      const size_t msg_len = snprintf(msg, sizeof(msg), "fire = %d\r\n", (int)ctx->fire);
      feedback(msg, msg_len);
  } else if (sscanf(buffer, "fire %u", &arg) == 1) {
    if (ctx->fire == 1 || ctx->fire == 0){
      ctx->fire = arg;
      gpio_put(FURNACE_FIRE_PIN, ctx->fire);
    } else {
      const char msg[] = "fire argument invalid!\r\n";
      const size_t msg_len = sizeof(msg)-1;
      feedback(msg, msg_len);
   }
  }
  else if (sscanf(buffer, "log %" STR(BUF_SIZE) "s %u", &str_arg, &arg) == 2) {
    if(arg >= 2) {
      const char msg[] = "log value invalid!\r\n";
      const size_t msg_len = sizeof(msg)-1;
      feedback(msg, msg_len);
    } else {
      set_log(str_arg, arg, &ctx->log_bits);
    }
  } else if (strncmp(buffer, "log\n", 4) == 0) {
    char msg[LOG_MSG_BUFFER_SIZE];
    const size_t msg_len = get_logs(msg, ctx->log_bits);
    feedback(msg, msg_len);
  } else if(memcmp(buffer, "help\n", 5) == 0) {

    const char msg[] = "help               \t\t shows this message\n"
                        "reboot            \t\t reboot device\n"
                        "fire [0,1]        \t\t sets fire pin\n"
                        "fire              \t\t prints current fire status\n"
                        "log <option> <0;1>\t\t sets output level on stdio\n"
                        "                  \t\t\t options:\n"
                        "                  \t\t\t\t server,\n"
                        "                  \t\t\t\t basic\n"
                        "                  \t\t\t 0 - off\n"
                        "                  \t\t\t 1 - on\n"
                        "log               \t\t prints names of turned on log options\n";
    const size_t msg_len = sizeof(msg)-1;
    feedback(msg, msg_len);
  }
}

static void
tcp_command_handler(furnace_context_t* ctx, struct tcp_pcb* tpcb)
{
  void
  send(const char* msg, const size_t msg_len)
  {
    tcp_server_send_data(ctx, tpcb, msg, msg_len);
  }

  command_handler(ctx, ctx->tcp.recv_buffer, &send);
}

static err_t
tcp_server_recv(void* ctx_, struct tcp_pcb* tpcb, struct pbuf* p, err_t err)
{
  furnace_context_t *ctx = (furnace_context_t*)ctx_;

  if (!p) {
    tcp_server_close(ctx);
    return err;
  }

  tcp_server_recv_(ctx, tpcb, p);
  //We are expecting only strings, we can manually terminate the string
  ctx->tcp.recv_buffer[p->tot_len] = '\0';

  pbuf_free(p);

  // Echo back for debugging
  // tcp_server_send_data(ctx, tpcb, ctx->recv_buffer, ctx->recv_len);

  tcp_command_handler(ctx, tpcb);

  log_stdout_server(ctx->log_bits, "tcp_server_recv: %.*s\n", p->tot_len, ctx->tcp.recv_buffer);

  return ERR_OK;
}

static void
tcp_server_err(void* ctx_, err_t err)
{
  furnace_context_t *ctx = (furnace_context_t*)ctx_;

  log_stdout_server(ctx->log_bits, "tcp_client_err_fn %d\n", err);
  tcp_server_close(ctx);
}

static err_t
tcp_server_accept(void* ctx_, struct tcp_pcb* client_pcb, err_t err)
{
  furnace_context_t *ctx = (furnace_context_t*)ctx_;

  if (err != ERR_OK || client_pcb == NULL) {
    log_stdout_server(ctx->log_bits, "Failure in accept\n");
    tcp_server_close(ctx);
    return ERR_VAL;
  }

  log_stdout_server(ctx->log_bits, "Client connected\n");

  ctx->tcp.client_pcb = client_pcb;
  tcp_arg(client_pcb, ctx);
  tcp_recv(client_pcb, tcp_server_recv);
  tcp_err(client_pcb, tcp_server_err);

  client_pcb->so_options |= SOF_KEEPALIVE;
  client_pcb->keep_intvl = 4000; /* 4 seconds */

  return ERR_OK;
}

static bool
tcp_server_open(void* ctx_)
{
  furnace_context_t *ctx = (furnace_context_t*)ctx_;

  log_stdout_server(ctx->log_bits,
                     "Starting server at %s on port %u\n",
                     ip4addr_ntoa(netif_ip4_addr(netif_list)),
                     TCP_PORT);

  struct tcp_pcb* pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
  if (!pcb) {
    log_stdout_server(ctx->log_bits, "Failed to create pcb\n");
    return false;
  }

  err_t err = tcp_bind(pcb, NULL, TCP_PORT);
  if (err) {
    log_stdout_server(ctx->log_bits, "Failed to bind to port %u\n", TCP_PORT);
    return false;
  }

  ctx->tcp.server_pcb = tcp_listen_with_backlog(pcb, 1);
  if (!ctx->tcp.server_pcb) {
    log_stdout_server(ctx->log_bits, "Failed to listen\n");
    if (pcb) {
      tcp_close(pcb);
    }
    return false;
  }

  tcp_arg(ctx->tcp.server_pcb, ctx);
  tcp_accept(ctx->tcp.server_pcb, tcp_server_accept);

  return true;
}

#if CONFIG_BACKEND_POLLER

#define BACKEND_RECV_BUF_SIZE ((uint16_t) sizeof(((furnace_context_t *)0)->backend.backend_buf))

static int
parse_backend_response_(const char *buf, uint16_t len)
{
  if (len < 4)
    return -1;

  const char *body = NULL;
  for (uint16_t i = 3; i < len; i++) {
    if (buf[i - 3] == '\r' && buf[i - 2] == '\n' && buf[i - 1] == '\r' && buf[i] == '\n') {
      body = buf + i + 1;
      break;
    }
  }

  if (!body)
    return -1;

  while (body < buf + len && (*body == ' ' || *body == '\r' || *body == '\n'))
    body++;

  if (body >= buf + len)
    return -1;

  if (*body == '0')
    return 0;

  if (*body == '1')
    return 1;

  return -1;
}

static int
parse_backend_response(furnace_context_t *ctx, const char *buf, uint16_t len)
{
  int ret = parse_backend_response_(buf, len);
  log_stdout_server(ctx->log_bits, "resp %d\n", ret);
  return ret;
}

static void
backend_close(furnace_context_t *ctx)
{
  if (ctx->backend.backend_pcb) {
    tcp_arg(ctx->backend.backend_pcb, NULL);
    tcp_recv(ctx->backend.backend_pcb, NULL);
    tcp_err(ctx->backend.backend_pcb, NULL);
    tcp_poll(ctx->backend.backend_pcb, NULL, 0);
    if (tcp_close(ctx->backend.backend_pcb) != ERR_OK)
      tcp_abort(ctx->backend.backend_pcb);
    ctx->backend.backend_pcb = NULL;
  }

  ctx->backend.backend_len = 0;
  ctx->backend.backend_busy = false;
}

static void
backend_err(void *arg, err_t err)
{
  furnace_context_t *ctx = (furnace_context_t *) arg;

  log_stdout_server(ctx->log_bits, "backend err %d\n", err);
  ctx->backend.backend_pcb = NULL;
  ctx->backend.backend_len = 0;
  ctx->backend.backend_busy = false;
}

static void
backend_apply_response(furnace_context_t *ctx)
{
  const int state = parse_backend_response(ctx, ctx->backend.backend_buf, ctx->backend.backend_len);

  if (state < 0)
    return;

  ctx->fire = (bool) state;
  gpio_put(FURNACE_FIRE_PIN, ctx->fire);
  log_stdout_server(ctx->log_bits, "backend fire = %d\n", state);
}

static err_t
backend_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err)
{
  furnace_context_t *ctx = (furnace_context_t *) arg;

  if (!p) {
    backend_apply_response(ctx);
    backend_close(ctx);
    return ERR_OK;
  }

  const uint16_t space = BACKEND_RECV_BUF_SIZE - ctx->backend.backend_len - 1;
  const uint16_t copy_len = p->tot_len > space ? space : p->tot_len;

  pbuf_copy_partial(p, ctx->backend.backend_buf + ctx->backend.backend_len, copy_len, 0);
  ctx->backend.backend_len += copy_len;
  ctx->backend.backend_buf[ctx->backend.backend_len] = '\0';
  tcp_recved(tpcb, p->tot_len);
  pbuf_free(p);

  if (parse_backend_response(ctx, ctx->backend.backend_buf, ctx->backend.backend_len) >= 0) {
    backend_apply_response(ctx);
    backend_close(ctx);
  }

  return ERR_OK;
}

static err_t
backend_connected(void *arg, struct tcp_pcb *tpcb, err_t err)
{
  furnace_context_t *ctx = (furnace_context_t *) arg;

  if (err != ERR_OK) {
    backend_close(ctx);
    return err;
  }

  static const char request[] =
    "GET / HTTP/1.1\r\n"
    "Host: " CONFIG_BACKEND_ADDR ":" STR(CONFIG_BACKEND_PORT) "\r\n"
    "\r\n";

  tcp_write(tpcb, request, sizeof(request) - 1, TCP_WRITE_FLAG_COPY);
  tcp_recv(tpcb, backend_recv);

  return ERR_OK;
}

static void
backend_poll(furnace_context_t *ctx)
{
  if (ctx->backend.backend_busy)
    backend_close(ctx);

  ip_addr_t addr;

  if (!ipaddr_aton(CONFIG_BACKEND_ADDR, &addr)) {
    log_stdout_server(ctx->log_bits, "backend: invalid addr %s\n", CONFIG_BACKEND_ADDR);
    return;
  }

  struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_V4);

  if (!pcb)
    return;

  ctx->backend.backend_pcb = pcb;
  ctx->backend.backend_len = 0;
  ctx->backend.backend_busy = true;
  ctx->backend.backend_buf[0] = '\0';

  tcp_arg(pcb, ctx);
  tcp_err(pcb, backend_err);

  if (tcp_connect(pcb, &addr, CONFIG_BACKEND_PORT, backend_connected) != ERR_OK)
    backend_close(ctx);
}

#endif /* CONFIG_BACKEND_POLLER */

static void
do_tcp_work(furnace_context_t *ctx, bool deadline_met)
{
  cyw43_arch_poll();

  // If disconnected, reset and setup listening
  if (ctx->tcp.server_pcb == NULL || ctx->tcp.server_pcb->state == CLOSED) {
    memset(&ctx->tcp, 0, sizeof(ctx->tcp));
    if (!tcp_server_open(ctx)) {
      tcp_server_close(ctx);
    }
  }
}

static void
init_stdio(furnace_context_t* ctx)
{
  ctx->stdio.parser = ctx->stdio.buffer;
  memset(&ctx->stdio.buffer, 0, BUF_SIZE);
}

static void
reset_stdio_data(furnace_context_t* ctx)
{
  memset(&ctx->stdio.buffer, 0, BUF_SIZE);
  ctx->stdio.parser = ctx->stdio.buffer;
}

static void
stdio_command_handler(furnace_context_t* ctx)
{
  void
  send_stdio(const char* msg, const size_t msg_len)
  {
    if(msg_len == 0) return;
    printf(msg);
  }

  command_handler(ctx, ctx->stdio.buffer, &send_stdio);
}

static void
do_stdio_work(furnace_context_t* ctx, bool deadline_met)
{
  while(1) {
    uint8_t c = getchar_timeout_us(0);

    if(c == (uint8_t) PICO_ERROR_TIMEOUT) return;

    if(ctx->stdio.parser == ctx->stdio.buffer + BUF_SIZE){
      printf("\nLines longer than %d are invalid!\nResetting stdio buffer.\n", BUF_SIZE);
      reset_stdio_data(ctx);
      return;
    }

    // User may change last sent character from lf to cr, vice versa or crlf
    // Although, in parsing command, we do not care how user sent this
    // and we are always putting '\n' at the end of command
    if(c == '\n' || c == '\r') {
      *ctx->stdio.parser = '\n';
      stdio_command_handler(ctx);
      reset_stdio_data(ctx);
      return;
    }

    *ctx->stdio.parser = c;
    ctx->stdio.parser++;
  }
}

static void
init_gpio(void)
{
  gpio_init(FURNACE_FIRE_PIN);
  gpio_set_dir(FURNACE_FIRE_PIN, GPIO_OUT);
  gpio_put(FURNACE_FIRE_PIN, 0);
}

static int
main_work_loop(void)
{
  furnace_context_t* ctx;

  ctx = malloc(sizeof(*ctx));

  if (!ctx) {
    return 1;
  }

  memset(ctx, 0, sizeof(*ctx));

  init_gpio();

  init_stdio(ctx);

  cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);

  while (1) {
    const absolute_time_t now = get_absolute_time();
    const bool deadline_met = now > ctx->update_deadline;

    do_tcp_work(ctx, deadline_met);
    do_stdio_work(ctx, deadline_met);

    if (deadline_met) {
#if CONFIG_BACKEND_POLLER
      backend_poll(ctx);
#endif
      ctx->update_deadline = make_timeout_time_ms(1000);
    }
 }

  free(ctx);

  return 0;
}

int spi_main(void);

static int
main_(void)
{
  DEBUG_printf("Connecting to Wi-Fi...\n");

  if (cyw43_arch_wifi_connect_timeout_ms(
        WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 5000)) {
    DEBUG_printf("failed to connect.\n");
    return 1;
  } else {
    DEBUG_printf("Connected.\n");
  }

  const int ret = main_work_loop();

  cyw43_arch_deinit();

  return ret;
}

int
main(void)
{
  stdio_init_all();

  if (cyw43_arch_init()) {
    DEBUG_printf("failed to initialise\n");
    return 1;
  }

  cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
  cyw43_arch_enable_sta_mode();

  while(1) {
    int ret = main_();

    if (ret)
      DEBUG_printf("main() failed with %d\n", ret);

    sleep_ms(3000);
  }
}
