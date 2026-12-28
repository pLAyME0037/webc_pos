#ifndef SRC_DB_SEED_H_
#define SRC_DB_SEED_H_

#include <stdbool.h>
#include <stddef.h>
#include "sql.h"
#include "db.h"

enum {
	SEED_ONCE = 1u << 0, /* Run on boot when gate allows. */
	SEED_DEV  = 1u << 1, /* Auto re-sync in WEBC_DEV=1 (disk preferred). */
	SEED_DEMO = 1u << 2, /* Run only when WEBC_DEMO=1 or `webc seed`. */
	SEED_CLI  = 1u << 3, /* Addressable via `webc seed run|export|diff`. */
};

enum {
	SEED_OPT_NONE  = 0,
	SEED_OPT_FORCE = 1u << 0, /* Bypass gate (CLI --force). */
};

typedef enum {
	SEED_GATE_NONE = 0,
	SEED_GATE_EMPTY_SQL,
	SEED_GATE_SHA256,
} Seed_Gate;

typedef struct Seed_Spec Seed_Spec;

typedef struct {
	const Seed_Spec *spec;
	const char *data;     /* Non-NULL for source-backed seeds. */
	size_t size;
	const char *sha256;   /* 64-char hex when source is loaded, else "". */
	unsigned opts;
} Seed_Ctx;

struct Seed_Spec {
	const char *name;
	const Db_Id *store;       /* &DB_PRIMARY or &DB_GEO. */
	unsigned modes;           /* Bitmask of SEED_*. */
	Seed_Gate gate;
	const char *gate_arg;     /* COUNT SQL for EMPTY_SQL; NULL for default sha key. */
	const char *source_path;  /* e.g. "./resource/i18n.tsv", or NULL. */
	bool tsv_unescape;        /* Unescape \\, \t, \n, \r in seed_tsv_iter. */

	/* Optional custom hooks (NULL = use dialect SQL loader if no source_path). */
	bool (*apply)(db_t *db, const Seed_Ctx *ctx);
	bool (*export_tsv)(db_t *db, const char *path);
	bool (*diff_tsv)(db_t *db, const char *path, bool *has_diff);
};

/* Registry & runner (mirrors db.h). */
bool seed_register(const Seed_Spec *spec);
const Seed_Spec *seed_find(const char *name);
size_t seed_count(void);
const Seed_Spec *seed_at(size_t index);

bool seed_run_store(db_t *db, Db_Id store, unsigned triggers, unsigned opts);
bool seed_run_one(db_t *db, const char *name, unsigned opts);
bool seed_export(db_t *db, const char *name, const char *path);
bool seed_diff(db_t *db, const char *name, const char *path, bool *has_diff);

/* Shared helpers used by seed modules. */
bool webc_demo_enabled(void);
bool seed_gate_empty(db_t *db, const char *count_sql, bool *empty);
bool seed_exec_dialect_sql(db_t *db, const char *stem); /* "./seeds/<stem>.<drv>.sql" */

bool seed_load_source(const char *path, bool prefer_disk,
					  Nob_String_Builder *disk_buf,
					  const char **out_data, size_t *out_size);
bool seed_sha_get(db_t *db, const char *cfg_key, char out[65]);
bool seed_sha_set(db_t *db, const char *cfg_key, const char sha[65]);

#define SEED_TSV_MAX_COLS 16
typedef bool (*Seed_Tsv_Row_Cb)(db_t *db,
								const Nob_String_View *fields,
								size_t nfields,
								void *ctx);

bool seed_tsv_iter(db_t *db, const char *data, size_t size,
				   bool unescape, Seed_Tsv_Row_Cb cb, void *ctx);
void seed_tsv_escape_append(Nob_String_Builder *sb, const char *s);
bool seed_tsv_write_atomic(const char *path, const char *header,
						   const Nob_String_Builder *body, size_t row_count);

/* Legacy entry points kept thin on top of seed_run_one(). */
bool seed_baseline_run(db_t *db);
bool seed_demo_run(db_t *db);
bool seed_geo_run(db_t *db);
void i18n_dev_export_if_enabled(void);

#endif
