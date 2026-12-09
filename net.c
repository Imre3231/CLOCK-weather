/*******************************************************************************
 * net.c - lwIP glue for the Wi-Fi station, SNTP time, HTTP/1.0 GET client
 *
 * The netif hands lwIP's Ethernet frames to Sta_Output and the station's
 * received frames to lwIP. DHCP starts with the link; SNTP and a second
 * DNS server (1.1.1.1, if DHCP gave only one) are set once the address
 * arrives. The HTTP client sends
 * "Connection: close" requests and reads until the server closes.
 ******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "online.h"
#include "wifi.h"
#include "board.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "lwip/apps/sntp.h"

static struct netif wifi_if;
static uint8_t  if_mac[6];
static uint32_t rnd = 0x9e3779b9u;
static uint32_t time_utc, time_ms, time_frac, time_count;    /* UTC at time_ms (+ time_frac ms) */
static uint8_t  sntp_on;
static const char *assert_text;
static uint8_t  frame[14 + 1500];

static struct
{
    HTTP_STATE      state;
    struct tcp_pcb *pcb;
    ip_addr_t       addr;
    char            req[1024];
    char           *buf;
    uint32_t        size, len, t0;
    uint8_t         overflow;
    int             status;
    const char     *body;
    const char     *error;
} h;

/* ------------------------------------------------------------------ platform */

uint32_t sys_now(void)
{
    return Delay_GetMs();
}

uint32_t Net_Random(void)
{
    rnd ^= Delay_GetTicks();
    rnd ^= rnd << 13;
    rnd ^= rnd >> 17;
    rnd ^= rnd << 5;
    return rnd;
}

void Net_Assert(const char *msg)
{
    assert_text = msg;
}

void Net_SetTimeUs(uint32_t utc, uint32_t us)
{
    time_utc = utc;
    time_frac = us / 1000u;
    time_ms = Delay_GetMs();
    time_count++;
}

void Net_GetTimeUs(uint32_t *utc, uint32_t *us)
{
    uint16_t ms = 0;

    *utc = 0;
    Net_UtcMs(utc, &ms);
    *us = ms * 1000u;
}

/* ------------------------------------------------------------------ interface */

static err_t link_output(struct netif *n, struct pbuf *p)
{
    (void)n;
    if (p->tot_len > sizeof frame || pbuf_copy_partial(p, frame, p->tot_len, 0) != p->tot_len)
        return ERR_IF;
    return Sta_Output(frame, p->tot_len) ? ERR_OK : ERR_IF;
}

static void sta_input(uint8_t *f, uint16_t len)
{
    struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_POOL);

    if (!p)
        return;
    if (pbuf_take(p, f, len) != ERR_OK || wifi_if.input(p, &wifi_if) != ERR_OK)
        pbuf_free(p);
}

static err_t if_init(struct netif *n)
{
    n->name[0] = 'w';
    n->name[1] = 'l';
    n->output = etharp_output;
    n->linkoutput = link_output;
    n->mtu = 1500;
    n->hwaddr_len = ETH_HWADDR_LEN;
    memcpy(n->hwaddr, if_mac, 6);
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    return ERR_OK;
}

void Net_Init(const uint8_t mac[6], const char *hostname)
{
    uint8_t i;

    for (i = 0; i < 6u; i++)
        rnd = rnd * 31u + mac[i];
    memcpy(if_mac, mac, 6);
    lwip_init();
    netif_add(&wifi_if, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, 0, if_init, ethernet_input);
    netif_set_hostname(&wifi_if, hostname);
    netif_set_default(&wifi_if);
    netif_set_up(&wifi_if);
    Sta_SetInput(sta_input);
    dhcp_start(&wifi_if);                       /* waits for the link */
}

NET_STATE Net_State(void)
{
    if (!netif_is_link_up(&wifi_if))
        return NET_DOWN;
    return dhcp_supplied_address(&wifi_if) ? NET_UP : NET_DHCP;
}

uint32_t Net_Address(uint8_t which)
{
    const ip4_addr_t *a = (which == 0u) ? netif_ip4_addr(&wifi_if) : (which == 1u) ? netif_ip4_gw(&wifi_if) :
                          ip_2_ip4(dns_getserver(0));

    return lwip_ntohl(ip4_addr_get_u32(a));
}

const char *Net_AssertText(void)
{
    return assert_text;
}

uint8_t Net_UtcMs(uint32_t *utc, uint16_t *ms)
{
    uint32_t t;

    if (!time_count)
        return 0;
    t = Delay_GetMs() - time_ms + time_frac;
    *utc = time_utc + t / 1000u;
    *ms = (uint16_t)(t % 1000u);
    return 1;
}

uint32_t Net_Time(void)
{
    uint32_t utc = 0;
    uint16_t ms;

    Net_UtcMs(&utc, &ms);
    return utc;
}

uint32_t Net_SyncTime(void)
{
    return time_count ? time_utc : 0u;
}

uint32_t Net_TimeCount(void)
{
    return time_count;
}

/* ------------------------------------------------------------------ HTTP */

static void http_fail(const char *why)
{
    if (h.pcb)
    {
        tcp_arg(h.pcb, 0);
        tcp_err(h.pcb, 0);
        tcp_recv(h.pcb, 0);
        tcp_abort(h.pcb);
        h.pcb = 0;
    }
    h.error = why;
    h.state = HTTP_FAIL;
}

/* The server closed: status line and end of the headers. Returns ERR_ABRT
 * if the connection had to be aborted (the receive callback passes it on). */
static err_t http_done(void)
{
    const char *p = strstr(h.buf, "\r\n\r\n");
    err_t r = ERR_OK;

    tcp_arg(h.pcb, 0);
    tcp_err(h.pcb, 0);
    tcp_recv(h.pcb, 0);
    if (tcp_close(h.pcb) != ERR_OK)
    {
        tcp_abort(h.pcb);
        r = ERR_ABRT;
    }
    h.pcb = 0;
    if (h.overflow)
        http_fail("answer too long");
    else if (sscanf(h.buf, "HTTP/%*u.%*u %d", &h.status) != 1 || !p)
        http_fail("not an HTTP answer");
    else
    {
        h.body = p + 4;
        h.state = HTTP_DONE;
    }
    return r;
}

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    uint32_t n;

    (void)arg;
    if (err != ERR_OK || !p)
    {
        if (p)
            pbuf_free(p);
        return http_done();
    }
    n = p->tot_len;
    if (n > h.size - 1u - h.len)
    {
        n = h.size - 1u - h.len;
        h.overflow = 1;
    }
    pbuf_copy_partial(p, h.buf + h.len, (u16_t)n, 0);
    h.len += n;
    h.buf[h.len] = 0;
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void on_err(void *arg, err_t err)
{
    (void)arg;
    h.pcb = 0;                                  /* lwIP has freed it */
    http_fail((err == ERR_RST) ? "connection reset" : (err == ERR_ABRT) ? "no answer from the server" :
              "connection failed");
}

static err_t on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK || tcp_write(pcb, h.req, (u16_t)strlen(h.req), TCP_WRITE_FLAG_COPY) != ERR_OK)
    {
        http_fail("cannot send the request");
        return ERR_ABRT;
    }
    tcp_output(pcb);
    h.state = HTTP_WAIT;
    return ERR_OK;
}

static void http_connect(void)
{
    if (!(h.pcb = tcp_new()))
    {
        http_fail("out of memory");
        return;
    }
    tcp_arg(h.pcb, 0);
    tcp_err(h.pcb, on_err);
    tcp_recv(h.pcb, on_recv);
    h.state = HTTP_CONNECT;
    if (tcp_connect(h.pcb, &h.addr, 80, on_connected) != ERR_OK)
        http_fail("cannot connect");
}

static void dns_found(const char *name, const ip_addr_t *addr, void *arg)
{
    (void)name;
    (void)arg;
    if (h.state != HTTP_DNS)
        return;
    if (!addr)
    {
        http_fail("host name not found");
        return;
    }
    h.addr = *addr;
    http_connect();
}

uint8_t Http_Get(const char *host, const char *path, char *buf, uint32_t size)
{
    err_t e;

    if (h.state >= HTTP_DNS && h.state <= HTTP_WAIT)
        return 0;
    memset(&h, 0, sizeof h);
    snprintf(h.req, sizeof h.req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: pic32-clock\r\n"
             "Accept: application/json\r\nConnection: close\r\n\r\n", path, host);
    h.buf = buf;
    h.size = size;
    buf[0] = 0;
    h.t0 = Delay_GetMs();
    h.state = HTTP_DNS;
    e = dns_gethostbyname(host, &h.addr, dns_found, 0);
    if (e == ERR_OK)
        http_connect();
    else if (e != ERR_INPROGRESS)
        http_fail("DNS error");
    return 1;
}

HTTP_STATE Http_State(void)
{
    return h.state;
}

int Http_Status(void)
{
    return h.status;
}

const char *Http_Body(void)
{
    return h.body ? h.body : "";
}

uint32_t Http_Length(void)
{
    return h.len;
}

const char *Http_Error(void)
{
    return h.error ? h.error : "";
}

/* ------------------------------------------------------------------ polling */

void Net_Poll(void)
{
    uint8_t up = (uint8_t)(Sta_State() == STA_UP);
    ip_addr_t dns;

    if (up && !netif_is_link_up(&wifi_if))
        netif_set_link_up(&wifi_if);
    else if (!up && netif_is_link_up(&wifi_if))
        netif_set_link_down(&wifi_if);

    if (!sntp_on && Net_State() == NET_UP)
    {
        sntp_on = 1;
        if (ip_addr_isany(dns_getserver(1)))
        {
            IP_ADDR4(&dns, 1, 1, 1, 1);
            dns_setserver(1, &dns);
        }
        sntp_setoperatingmode(SNTP_OPMODE_POLL);
        sntp_setservername(0, NET_NTP_SERVER);
        sntp_init();
    }

    if (h.state >= HTTP_DNS && h.state <= HTTP_WAIT && Delay_GetMs() - h.t0 > NET_HTTP_TIMEOUT_MS)
        http_fail("timeout");
    sys_check_timeouts();
}
