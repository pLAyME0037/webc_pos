#include "third_party/nob/nob.h"
#include "../auth/auth.h"
#include "../i18n/i18n.h"
#include "../http/serve.h"
#include "../report/report.h"

typedef enum {
    TEL_PUBLIC = 0,
    TEL_SIGNED_IN,
    TEL_STAFF,
} Tel_Access;

typedef struct {
    const char *path;
    const char *title;
    const char *group;
    const char *perm;
    Tel_Access  access;
    bool        dev_only;
} Tel_Route;

static const Tel_Route tel_routes[] = {
    { "/dashboard",             "Overview",          "Dashboard",  NULL,              TEL_STAFF,     false },
    { "/pos/products",          "Products",          "Catalog",    "SD.PRODUCT.MGMT", TEL_STAFF,     false },
    { "/pos/categories",        "Categories",        "Catalog",    "SD.PRODUCT.MGMT", TEL_STAFF,     false },
    { "/pos/sale",              "New Sale",          "Sales",      "SD.SELL",         TEL_STAFF,     false },
    { "/pos/orders",            "Orders",            "Sales",      "SD.SELL",         TEL_STAFF,     false },
    { "/pos/shifts",            "Shifts",            "Sales",      "SD.SELL",         TEL_STAFF,     false },
    { "/pos/deliveries",        "Deliveries",        "Sales",      NULL,              TEL_STAFF,     false },
    { "/pos/finance",           "Finance",           "Finance",    "SD.FINANCE",      TEL_STAFF,     false },
    { "/pos/finance/periods",   "Periods",           "Finance",    "SD.FINANCE",      TEL_STAFF,     false },
    { "/pos/receive",           "Receive",           "Finance",    "SD.STOCK.ADJUST", TEL_STAFF,     true  },
    { "/pos/customers",         "Customers",         "Party",      "SD.SELL",         TEL_STAFF,     false },
    { "/pos/users",             "Users",             "Party",      "SD.USER.MGMT",    TEL_STAFF,     false },
    { "/pos/staff",             "Staff",             "Party",      "SD.USER.MGMT",    TEL_STAFF,     false },
    { "/pos/org",               "Org Units",         "Party",      "SD.USER.MGMT",    TEL_STAFF,     false },
    { "/pos/stocks",            "Stocks",            "Inventory",  "SD.STOCK.ADJUST", TEL_STAFF,     false },
    { "/pos/stocks/provenance", "Stock Audit Trail", "Inventory",  "SD.STOCK.ADJUST", TEL_STAFF,     false },
    { "/pos/roles",             "Roles",             "Access",     "SD.USER.MGMT",    TEL_STAFF,     false },
    { "/pos/permissions",       "Permissions",       "Access",     "SD.USER.MGMT",    TEL_STAFF,     false },
    { "/pos/provinces",         "Provinces",         "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/districts",         "Districts",         "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/communes",          "Communes",          "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/villages",          "Villages",          "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/geo",               "CAM-Geo",           "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/dictionaries",      "Dictionaries",      "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/i18n",              "Languages",         "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/config",            "Configs",           "Config",     "SD.SETTINGS",     TEL_STAFF,     false },
    { "/pos/alerts",            "Alerts",            "Monitoring", "SD.AUDIT",        TEL_STAFF,     false },
    { "/pos/audit",             "Audit",             "Monitoring", "SD.AUDIT",        TEL_STAFF,     false },
    { "/reports",               "Reports",           "Reports",    "SD.REPORT.VIEW",  TEL_STAFF,     false },
    { "/accounts",              "Accounts",          "Account",    NULL,              TEL_SIGNED_IN, false },
    { "/account",               "My Account",        "Account",    NULL,              TEL_SIGNED_IN, false },
    { "/users",                 "Demo Users",        "Demo",       NULL,              TEL_PUBLIC,    false },
    { "/notes",                 "Notes",             "Demo",       NULL,              TEL_PUBLIC,    false },
    { "/people",                "People",            "Demo",       NULL,              TEL_PUBLIC,    false },
    { "/version",               "Version",           "Demo",       NULL,              TEL_PUBLIC,    false },
    { "/api/notes",             "API Notes",         "Demo",       NULL,              TEL_PUBLIC,    false },
    { "/",                      "Storefront",        "Store",      NULL,              TEL_PUBLIC,    false },
    { "/cart",                  "Cart",              "Store",      NULL,              TEL_PUBLIC,    false },
};

/* Escapes <, >, & as \uXXXX so a translated label containing </script>
 * cannot break out of the JSON script tag. */
static void tel_append_json_str(String_Builder *sb, const char *s) {
    sb_append_cstr(sb, "\"");
    if (s) {
        for (const unsigned char *p = (const unsigned char *) s; *p; ++p) {
            unsigned char c = *p;
            if (c == '"')       sb_append_cstr(sb, "\\\"");
            else if (c == '\\') sb_append_cstr(sb, "\\\\");
            else if (c == '<')  sb_append_cstr(sb, "\\u003c");
            else if (c == '>')  sb_append_cstr(sb, "\\u003e");
            else if (c == '&')  sb_append_cstr(sb, "\\u0026");
            else if (c == '\n') sb_append_cstr(sb, "\\n");
            else if (c == '\r') sb_append_cstr(sb, "\\r");
            else if (c == '\t') sb_append_cstr(sb, "\\t");
            else if (c < 0x20)  sb_appendf(sb, "\\u%04x", c);
            else                sb_append_buf(sb, (const char *) &c, 1);
        }
    }
    sb_append_cstr(sb, "\"");
}

static void tel_add_route(String_Builder *sb, bool *first,
                          const char *path, const char *title,
                          const char *group, const char *perm)
{
    if (!*first) sb_append_cstr(sb, ",");
    *first = false;
    sb_append_cstr(sb, "{\"path\":");
    tel_append_json_str(sb, path);
    sb_append_cstr(sb, ",\"title\":");
    tel_append_json_str(sb, title);
    sb_append_cstr(sb, ",\"group\":");
    tel_append_json_str(sb, group);
    sb_append_cstr(sb, ",\"perm\":");
    tel_append_json_str(sb, perm ? perm : "");
    sb_append_cstr(sb, "}");
}

static void tel_render_data(String_Builder *sb,
                            const Auth_User *au,
                            const char *current_path)
{
    bool signed_in = au && au->id && au->id[0];
    bool is_admin = signed_in && au->user_type
                    && strcmp(au->user_type, "ADMIN") == 0;
    bool first = true;

    sb_append_cstr(sb, "<script type=\"application/json\" id=\"telescope-data\">{\"user\":");
    tel_append_json_str(sb, signed_in ? au->id : "");
    sb_append_cstr(sb, ",\"current\":");
    tel_append_json_str(sb, current_path ? current_path : "");
    sb_append_cstr(sb, ",\"routes\":[");

    for (size_t i = 0; i < sizeof(tel_routes) / sizeof(tel_routes[0]); ++i) {
        const Tel_Route *r = &tel_routes[i];
        if (r->dev_only && !webc_dev_mode()) continue;
        if (r->access == TEL_SIGNED_IN && !signed_in) continue;
        if (r->access == TEL_STAFF) {
            if (!is_admin) continue;
            if (r->perm && !auth_has_perm(r->perm)) continue;
        }
        const char *tkey = temp_sprintf("nav.%s", r->title);
        const char *title = tr(tkey, r->title);
        const char *gkey = temp_sprintf("nav.%s", r->group);
        const char *group = tr(gkey, r->group);
        tel_add_route(sb, &first, r->path, title, group, r->perm);
    }

    if (is_admin && auth_has_perm("SD.REPORT.VIEW")) {
        const char *gkey = "nav.Reports";
        const char *group = tr(gkey, "Reports");
        for (size_t i = 0; i < report_registry_count; ++i) {
            const Report_Def *rep = &report_registry[i];
            const char *path = temp_sprintf("/reports/%s.html", rep->id);
            const char *tkey = temp_sprintf("report.%s.title", rep->id);
            const char *title = tr(tkey, rep->khmer_title);
            tel_add_route(sb, &first, path, title, group, "SD.REPORT.VIEW");
        }
    }

    sb_append_cstr(sb, "]}</script>\n");
}

// Sidebar identity HTML: the signed-in user's picture (ringed by account
// status) or an initials circle; nobody signed in -> generic workspace
// avatar. Temp-arena owned.
static const char *sidebar_avatar_html(const Auth_User *au) {
    const char *ring = "";
    if (au && au->status && au->status[0]) {
        if (strcmp(au->status, "ACTIVE") == 0)         ring = " ring-2 cat:ring-blue";
        else if (strcmp(au->status, "INACTIVE") == 0)  ring = " ring-2 cat:ring-peach";
        else if (strcmp(au->status, "SUSPENDED") == 0) ring = " ring-2 cat:ring-red";
    }
    if (au && au->profile_pic && au->profile_pic[0]) {
        String_Builder sb = {0};
        sb_append_cstr(&sb, "<img src=\"");
        sb_append_html_escaped(&sb, au->profile_pic);
        sb_append_cstr(&sb, temp_sprintf(
            "\" alt=\"\" class=\"h-10 w-10 rounded-full object-cover shrink-0%s\">",
            ring));
        sb_append_null(&sb);
        const char *out = temp_strdup(sb.items);
        sb_free(sb);
        return out;
    }
    const char *name = (au && au->name && au->name[0]) ? au->name : "";
    char initial[8] = {0};
    if (name[0]) {
        const unsigned char *p = (const unsigned char *) name;
        size_t n = 1;
        if ((p[0] & 0xE0) == 0xC0)      n = 2;
        else if ((p[0] & 0xF0) == 0xE0) n = 3;
        else if ((p[0] & 0xF8) == 0xF0) n = 4;
        memcpy(initial, name, n < sizeof(initial) ? n : sizeof(initial) - 1);
    }
    String_Builder init_sb = {0};
    if (initial[0]) {
        sb_append_html_escaped(&init_sb, initial);
    } else {
        sb_append_cstr(&init_sb, "?");
    }
    sb_append_null(&init_sb);
    const char *out = temp_sprintf(
        "<span class=\"h-10 w-10 rounded-full shrink-0 inline-flex"
        " items-center justify-center text-sm font-semibold"
        " cat:bg-gray-400 cat:text-gray-600%s\">%s</span>",
        ring, init_sb.items);
    sb_free(init_sb);
    return out;
}

void render_page_header(String_Builder *sb,
                        const char     *page_title,
                        const char     *current_path)
{
    const Auth_User *au = auth_current_user();
    // Sidebar card: name + role (fallback email, then the workspace label).
    const char *u_name = (au && au->name && au->name[0]) ? au->name : "";
    const char *u_sub;
    if (au && au->role && au->role[0])       u_sub = au->role;
    else if (au && au->email && au->email[0]) u_sub = au->email;
    else                                      u_sub = "Staff workspace";
    const char *u_avatar = sidebar_avatar_html(au);
#define PAGE_TITLE page_title
// Phase 12: <html lang> follows the active language, the top bar carries
// the language <select> (back = the page being rendered).
#define HTML_LANG i18n_html_lang()
#define LANG_FORM i18n_lang_form_html(current_path)
// Phase 13: sidebar card renders the signed-in session user (auth.c), not
// the first row of the users table.
#define SIDEBAR_AVATAR_RAW u_avatar
#define SIDEBAR_NAME u_name
#define SIDEBAR_SUB u_sub
#include "../../build/h_to_html/layout/header.h"
#undef SIDEBAR_SUB
#undef SIDEBAR_NAME
#undef SIDEBAR_AVATAR_RAW
#undef LANG_FORM
#undef HTML_LANG
#undef PAGE_TITLE
}
