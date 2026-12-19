#ifndef CORE_SERVE_H_
#define CORE_SERVE_H_

#include <stdbool.h>
#include "third_party/nob/nob.h"
#include "id.h"

typedef struct {
    int            client_fd;
    Route_Id       route_id;   // id segment of ROUTE_ID_ACTION URIs (parsed once)
    String_Builder request;
    String_Builder response;
    String_Builder body;
    String_View    method;
    String_View    uri;
    String_View    query_string;
    // Full "Set-Cookie: ...\r\n" header lines queued by handlers through
    // http_set_cookie() and emitted by the next http_render_*() call
    // (cleared per request in sc_reset). A builder, not one slot: a single
    // storefront response may set both the cart and visitor cookies.
    String_Builder cookie_headers;
} Serve_Context;

void sc_reset(Serve_Context *sc);
void serve_request(Serve_Context *sc);
void coroutine_server_run(const char *addr, uint16_t port);

const char *http_reason_phrase_by_status_code(int status_code);
void http_render_response(Serve_Context *sc, int status_code, const char *content_type, String_View body);
// As http_render_response, plus a Content-Disposition: attachment header
// (report downloads).
void http_render_response_attachment(Serve_Context *sc, const char *content_type, const char *filename, String_View body);
void http_render_redirect(Serve_Context *sc, int status_code, const char *location);
// Target for post-mutation redirects: a validated ?redirect= path when the
// form supplied one (master-detail page actions), else `fallback`.
const char *http_redirect_target(Serve_Context *sc, const char *fallback);
// First request header with this name (case-insensitive), sliced from the
// raw request head; empty view when absent.
String_View http_req_header(Serve_Context *sc, const char *name);
// Value of `name` inside the Cookie request header. Cart/session values are
// url-safe by construction, so no decoding happens here. False when absent.
bool http_cookie_find(Serve_Context *sc, const char *name, String_View *out);
// Queue the value of the Set-Cookie response header for the next render
// (login session / cart cookie, including clears via Max-Age=0).
void http_set_cookie(Serve_Context *sc, const char *value);
void render_page_shell(Serve_Context *sc, String_View title, String_View content);
void serve_error(Serve_Context *sc, int status_code);
// Deployment flag (wiki/finance.md Stage 7): WEBC_DEV=1 turns on
// developer-only routes and their nav entries - today the GRN receive
// page (/pos/receive). Production never sets it, so the route 404s and
// the sidebar entry does not exist. Read live from the environment so a
// test server can flip it per process.
bool webc_dev_mode(void);
void serve_resource(Serve_Context *sc, const char *resource_path, const char *content_type);
bool bundle_find_data(const char *file_path, const unsigned char **data, size_t *size);
size_t bundle_migration_count(void);
bool   bundle_migration_at(size_t index, const char **path,
                           const unsigned char **data, size_t *size);
void serve_ok(Serve_Context *sc);
void sb_append_html_escaped(String_Builder *sb, const char *s);
// Length-bounded variant for views into a larger buffer (a reject-report
// line is not NUL-terminated on its own).
void sb_append_html_escaped_buf(String_Builder *sb, const char *s, size_t n);
void sb_append_json_escaped(String_Builder *sb, const char *s);
bool json_find_string(String_View body, const char *key, String_View *out);
bool json_find_int(String_View body, const char *key, long long *out);

#endif // CORE_SERVE_H_
