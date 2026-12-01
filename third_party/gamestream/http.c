/*
 * Minimal HTTP client for libgamestream (no libcurl dependency).
 * Supports plain HTTP GET. HTTPS is reported as unsupported; callers
 * (load_server_status) fall back to HTTP automatically.
 */

#include "http.h"
#include "errors.h"

#include <ctype.h>
#include <netdb.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <openssl/ssl.h>
#include <openssl/err.h>

static int debug_mode;
static char g_keydir[4096] = {0};

PHTTP_DATA http_create_data() {
  PHTTP_DATA data = malloc(sizeof(HTTP_DATA));
  if (!data) return NULL;
  data->memory = malloc(1);
  if (!data->memory) { free(data); return NULL; }
  data->memory[0] = 0;
  data->size = 0;
  return data;
}

void http_free_data(PHTTP_DATA data) {
  if (!data) return;
  free(data->memory);
  free(data);
}

int http_init(const char* keyDirectory, int logLevel) {
  if (keyDirectory) snprintf(g_keydir, sizeof(g_keydir), "%s", keyDirectory);
  debug_mode = logLevel >= 2;
  return GS_OK;
}

static int parse_url(const char* url, char* host, size_t hostlen, int* port,
                     const char** path, int* is_https) {
  *is_https = 0;
  *port = 80;
  if (!strncmp(url, "http://", 7)) {
    url += 7;
  } else if (!strncmp(url, "https://", 8)) {
    url += 8;
    *is_https = 1;
    *port = 443;
  } else {
    return -1;
  }
  const char* slash = strchr(url, '/');
  const char* colon = strchr(url, ':');
  const char* host_end = slash ? slash : url + strlen(url);
  if (colon && colon < host_end) {
    size_t n = (size_t)(colon - url);
    if (n >= hostlen) return -1;
    memcpy(host, url, n);
    host[n] = 0;
    *port = atoi(colon + 1);
  } else {
    size_t n = (size_t)(host_end - url);
    if (n >= hostlen) return -1;
    memcpy(host, url, n);
    host[n] = 0;
  }
  *path = slash ? slash : "/";
  return 0;
}

static int connect_to(const char* host, int port) {
  struct addrinfo hints;
  struct addrinfo* res = NULL;
  char portstr[16];
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  snprintf(portstr, sizeof(portstr), "%d", port);
  if (getaddrinfo(host, portstr, &hints, &res) != 0) return -1;

  int fd = -1;
  for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) continue;
    struct timeval tv = {15, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  return fd;
}


static char* https_fetch(const char* host, int port, const char* path, size_t* outlen) {
  *outlen = 0;
  int fd = connect_to(host, port);
  if (fd < 0) { gs_error = "Connection failed"; return NULL; }

  SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
  if (!ctx) { close(fd); gs_error = "SSL init failed"; return NULL; }
  SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
  if (g_keydir[0]) {
    char cp[4200], kp[4200];
    snprintf(cp, sizeof(cp), "%s/client.pem", g_keydir);
    snprintf(kp, sizeof(kp), "%s/key.pem", g_keydir);
    if (SSL_CTX_use_certificate_file(ctx, cp, SSL_FILETYPE_PEM) != 1)
      fprintf(stderr, "[https] load client cert failed: %s\n", cp);
    else if (SSL_CTX_use_PrivateKey_file(ctx, kp, SSL_FILETYPE_PEM) != 1)
      fprintf(stderr, "[https] load client key failed: %s\n", kp);
    else
      fprintf(stderr, "[https] client cert loaded\n");
  }

  SSL* ssl = SSL_new(ctx);
  if (!ssl) { SSL_CTX_free(ctx); close(fd); gs_error = "SSL init failed"; return NULL; }
  SSL_set_fd(ssl, fd);

  char* buf = NULL;
  if (SSL_connect(ssl) != 1) {
    fprintf(stderr, "[https] SSL_connect failed err=%d\n", SSL_get_error(ssl, 0));
    gs_error = "SSL connect failed";
  } else {
    char req[8192];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.1\r\nHost: %s:%d\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                     path, host, port);
    if (n > 0) {
      int w = SSL_write(ssl, req, n);
      fprintf(stderr, "[https] req n=%d written=%d ssl_err=%d\n", n, w, SSL_get_error(ssl, w));
    }
    size_t cap = 65536, len = 0;
    buf = malloc(cap);
    if (buf) {
      for (;;) {
        if (len + 4096 + 1 > cap) {
          cap *= 2;
          char* nb = realloc(buf, cap);
          if (!nb) { free(buf); buf = NULL; break; }
          buf = nb;
        }
        int r = SSL_read(ssl, buf + len, (int)(cap - len - 1));
        if (r <= 0) {
          int err = SSL_get_error(ssl, r);
          fprintf(stderr, "[https] read %d err=%d after %zu\n", r, err, len);
          ERR_print_errors_fp(stderr);
          break;
        }
        len += (size_t)r;
      }
      if (buf) { buf[len] = 0; *outlen = len; }
    }
  }
  if (buf && *outlen) fprintf(stderr, "[https] resp(%zu): %.400s\n", *outlen, buf);
  SSL_free(ssl);
  SSL_CTX_free(ctx);
  close(fd);
  return buf;
}

static char* read_all(int fd, size_t* outlen) {
  size_t cap = 65536, len = 0;
  char* buf = malloc(cap);
  if (!buf) return NULL;
  for (;;) {
    if (len + 4096 + 1 > cap) {
      cap *= 2;
      char* nb = realloc(buf, cap);
      if (!nb) { free(buf); return NULL; }
      buf = nb;
    }
    ssize_t n = recv(fd, buf + len, cap - len - 1, 0);
    if (n <= 0) {
      if (n < 0) fprintf(stderr, "[http] recv errno=%d (%s) after %zu bytes\n", errno, strerror(errno), len);
      else fprintf(stderr, "[http] server closed after %zu bytes\n", len);
      break;
    }
    len += (size_t)n;
  }
  buf[len] = 0;
  *outlen = len;
  return buf;
}

static size_t decode_chunked(const char* body, size_t len, char** out) {
  char* buf = malloc(len + 1);
  size_t o = 0;
  const char* p = body;
  const char* end = body + len;
  if (!buf) { *out = NULL; return 0; }
  while (p < end) {
    char* e = NULL;
    unsigned long sz = strtoul(p, &e, 16);
    if (e == p || sz == 0) break;
    p = e;
    while (p < end && (*p == '\r' || *p == '\n')) p++;
    if (p + sz > end) sz = (unsigned long)(end - p);
    memcpy(buf + o, p, sz);
    o += sz;
    p += sz;
    while (p < end && (*p == '\r' || *p == '\n')) p++;
  }
  buf[o] = 0;
  *out = buf;
  return o;
}

int http_request(char* url, PHTTP_DATA data) {
  char host[256];
  int port = 80;
  const char* path = "/";
  int is_https = 0;

  if (parse_url(url, host, sizeof(host), &port, &path, &is_https) != 0) {
    gs_error = "Invalid URL";
    return GS_FAILED;
  }
  fprintf(stderr, "[http] FULLURL %s%s\n", is_https ? "https://" : "", url);

  size_t rawlen = 0;
  char* raw = NULL;
  if (is_https) {
    raw = https_fetch(host, port, path, &rawlen);
  } else {
    int fd = connect_to(host, port);
    if (fd < 0) {
      gs_error = "Connection failed";
      return GS_FAILED;
    }
    char req[8192];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.1\r\nHost: %s:%d\r\nAccept: */*\r\n"
                     "Connection: close\r\n\r\n",
                     path, host, port);
    if (n > 0) {
      ssize_t sent = send(fd, req, (size_t)n, 0);
      fprintf(stderr, "[http] REQ n=%d sent=%zd errno=%d host=%s port=%d head=%.100s\n",
              n, sent, errno, host, port, req);
    }
    raw = read_all(fd, &rawlen);
    close(fd);
  }
  if (!raw) {
    if (!gs_error) gs_error = "Read failed";
    return GS_FAILED;
  }
  if (debug_mode) printf("GET %s -> %zu bytes\n", url, rawlen);

  char* hdr_end = strstr(raw, "\r\n\r\n");
  if (!hdr_end) {
    fprintf(stderr, "[http] no header end: url_len=%zu rawlen=%zu\n", strlen(url), rawlen);
    if (rawlen > 0) fprintf(stderr, "[http] first bytes: %.300s\n", raw);
    free(raw);
    gs_error = "Malformed response";
    return GS_FAILED;
  }

  int status = 0;
  sscanf(raw, "HTTP/%*d.%*d %d", &status);
  if (status >= 400) {
    free(raw);
    gs_error = "HTTP error status";
    return GS_FAILED;
  }

  char* body = hdr_end + 4;
  size_t body_len = rawlen - (size_t)(body - raw);
  fprintf(stderr, "[http] RESP(%zu): %.220s\n", body_len, body);
  char* chunked_test = strcasestr(raw, "Transfer-Encoding: chunked");

  free(data->memory);
  data->memory = NULL;
  data->size = 0;

  if (chunked_test) {
    data->size = decode_chunked(body, body_len, &data->memory);
  } else {
    data->memory = malloc(body_len + 1);
    if (!data->memory) { free(raw); return GS_OUT_OF_MEMORY; }
    memcpy(data->memory, body, body_len);
    data->memory[body_len] = 0;
    data->size = body_len;
  }
  free(raw);
  if (!data->memory) return GS_OUT_OF_MEMORY;

  if (debug_mode) printf("Response:\n%s\n", data->memory);
  return GS_OK;
}

void http_cleanup(void) {}
