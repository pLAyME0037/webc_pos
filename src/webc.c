#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdbool.h>

/* OS gate: sockets for the port probe, and -- on POSIX only -- the
 * fork()/waitpid() machinery the dev watcher is built on. */
#include "src/platform/platform.h"
#ifndef WEBC_WINDOWS
#  include <sys/wait.h>
#endif

#define NOB_IMPLEMENTATION
#define NOB_STRIP_PREFIX
#define NOB_NO_ECHO

#include "third_party/nob/nob.h"
#include "src/http/serve.h"
#include "src/db/db.h"
#include "src/db/seed.h"
#include "src/core/debug.h"
// Only the startup-banner timestamp is needed here, and it lives in its own
// header on purpose: bundle.h is #included by serve.c too, so a timestamp
// inside bundle.h would recompile that file on every run.
#include "build/build_time.h"

#define STR(x) STR2_ELECTRIC_BOOGALOO(x)
#define STR2_ELECTRIC_BOOGALOO(x) #x
#define DEFAULT_SERVER_ADDRESS "127.0.0.1"
#define DEFAULT_SERVE_PORT 8080
#define DEFAULT_COMMAND "help"

/* ---- Default database ----------------------------------------------------
 * The ONE place to edit the connection string: change it, rebuild
 * (`./build/bin/nob`). Precedence (documented here, nowhere else):
 *   WEBC_DB > WEBC_CONNECTION_STRING > WEBC_DEFAULT_DSN > nothing.
 * Nothing set = no connection is ever attempted; DB routes answer
 * "no database configured".
 *
 * Examples:
 *   "mysql:user=root;password=secret;database=webc;socket=/run/mysqld/mysqld.sock"
 *   "postgres:host=127.0.0.1;port=5432;database=webc"   (driver: stub)
 *   "/srv/data/webc.db"                                 (sqlite file)
 *
 * Dialect = the DSN prefix (`mysql:` / `postgres:`, else sqlite), or the
 * WEBC_DEFAULT_SQL env pin. Tests set WEBC_DB, so they win over this. */
static const char *WEBC_DEFAULT_DSN = "~/sqlite3/webc_pos/main";
// Alternative (uncomment, comment the line above):
// static const char *WEBC_DEFAULT_DSN = "mysql:user=root;"
//                                       "password=;"
//                                       "database=webc_pos;"
//                                       "socket=/run/mysqld/mysqld.sock";

typedef struct Command {
    const char *name;
    const char *description;
    const char *signature;      // NULL means no signature
    bool (*run)(struct Command *self, const char *program_name, int argc, char **argv);
} Command;

typedef enum {
    DESCRIPTION_SHORT,
    DESCRIPTION_FULL,
} Description_Type;

/* The watch-rebuild-relaunch loop below is built on fork()/exec()/
 * waitpid(), none of which Windows has -- see the dev_run() stub further
 * down. Everything else in this file is plain C and stays outside. */
#ifndef WEBC_WINDOWS

static bool dev_visit_file(Walk_Entry entry) {
    if (entry.type != FILE_REGULAR) return true;
    uint64_t *hash = entry.data;
    String_View path = sv_from_cstr(entry.path);
    // Generate / vendored files that must nerver trigger a rebuild
    if (sv_ends_with(path, sv_from_cstr("css/output.css"))) return true;
    if (sv_starts_with(path, sv_from_cstr("third_party/sqlite-amalgamation-3540100/"))) return true;
    struct stat st;
    if (stat(entry.path, &st) != 0) return true;
    uint64_t h = (uint64_t)st.st_mtime;
    h ^= ((uint64_t)st.st_size << 32) | (uint64_t)st.st_size;
    h *= 0x100000001b3ull; // FNV-1a 64-bit prime
    *hash ^= h;
    return true;
}

static uint64_t dev_watch_signature(void) {
    uint64_t hash = 0;
    const char *roots[] = {
        "display",
        "src",
        "css",
        "js",
        "resource",
        "migrations",
        "seeds",
        "nob.c"
    };
    for (size_t i = 0; i < ARRAY_LEN(roots); ++i) {
        File_Type type = get_file_type(roots[i]);
        if (type == FILE_DIRECTORY) {
            uint64_t dir_hash = 0;
            walk_dir(roots[i], dev_visit_file, .data = &dir_hash);
            hash ^= dir_hash;
        } else if (type == FILE_REGULAR) {
            dev_visit_file((Walk_Entry) {
                .path = roots[i],
                .type = FILE_REGULAR,
                .data = &hash,
            });
        }
    }
    return hash;
}

int dev_run_build(void) {
    if (webc_debug_enabled(WEBC_DEBUG_TOPIC_BUILD)) {
        webc_debug_log("dev: spawning ./build/bin/nob (TT_DEBUG=%s)",
                       webc_debug_spec());
    }
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execl("./build/bin/nob", "./build/bin/nob", (char *)NULL);
        perror("dev: execl ./build/bin/nob");
        _exit(127);
    }

    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        if (webc_debug_enabled(WEBC_DEBUG_TOPIC_BUILD)) {
            webc_debug_log("dev: nob exited with status %d", WEXITSTATUS(status));
        }
        return WEXITSTATUS(status);
    }
    return -1;
}

static bool dev_port_in_use(const char *addr, uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    inet_pton(AF_INET, addr, &sa.sin_addr);
    bool in_use = connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0;
    close(fd);
    return in_use;
}

static void dev_stop_server(pid_t *server_pid) {
    if (*server_pid <= 0) return;
    kill(*server_pid, SIGTERM);
    waitpid(*server_pid, NULL, 0);
    *server_pid = 0;
}

static bool dev_server_alive(pid_t *server_pid) {
    if (*server_pid <= 0) return false;
    int status = 0;
    if (waitpid(*server_pid, &status, WNOHANG) == *server_pid) {
        if (WIFSIGNALED(status)) {
            printf("dev: server crashed (signal %d)\n", WTERMSIG(status));
        }
        *server_pid = 0;
        return false;
    }
    return true;
}

typedef enum {
    DEV_LAUNCH_OK,
    DEV_LAUNCH_PORT_BUSY,
    DEV_LAUNCH_FAILED,
} Dev_Launch_Result;

static Dev_Launch_Result dev_launch_server(pid_t      *server_pid,
                                           const char *addr,
                                           uint16_t    port)
{
    if (dev_port_in_use(addr, port)) return DEV_LAUNCH_PORT_BUSY;

    pid_t pid = fork();
    if (pid < 0) {
        perror("dev: fork");
        return DEV_LAUNCH_FAILED;
    }
    if (pid == 0) {
        char port_buf[16] = {0};
        snprintf(port_buf, sizeof(port_buf), "%d", port);
        setenv("WEBC_DEV", "1", 0);
        execl("./build/bin/webc", "webc", "serve", port_buf, (char *)NULL);
        perror("dev: execl ./build/bin/webc");
        _exit(1);
    }

    *server_pid = pid;
    printf("dev: server up (pid %d)\n", pid);
    return DEV_LAUNCH_OK;
}
#endif /* !WEBC_WINDOWS */

void command_describe(struct Command   command,
                      const char      *program_name,
                      int              pad,
                      Description_Type description_type)
{
    printf("%*s%s %s", pad, "", program_name, command.name);
    if (command.signature) printf(" %s", command.signature);
    printf("\n");
    if (command.description) {
        switch (description_type) {
        case DESCRIPTION_SHORT: {
            String_View description = sv_from_cstr(command.description);
            String_View short_description = sv_chop_by_delim(&description, '\n');
            printf("%*s    "SV_Fmt"\n", pad, "", SV_Arg(short_description));
            String_View rest = sv_trim(description);
            if (rest.count != 0) printf("%*s    ...\n", pad, "");
        } break;
        case DESCRIPTION_FULL: {
            String_View description = sv_from_cstr(command.description);
            while (description.count > 0) {
                String_View line = sv_chop_by_delim(&description, '\n');
                printf("%*s    "SV_Fmt"\n", pad, "", SV_Arg(line));
            }
        } break;
        default: UNREACHABLE("description_type");
        }
    }
}

bool version_run(Command *self, const char *program_name, int argc, char **argv) {
    UNUSED(self);
    UNUSED(program_name);
    UNUSED(argc);
    UNUSED(argv);
    fprintf(stderr, "WEBC BUILD TIME:   "WEBC_BUILD_TIME"\n");
    return true;
}

bool serve_run(Command *self, const char *program_name, int argc, char **argv) {
    UNUSED(self);
    UNUSED(program_name);

    const char *addr = DEFAULT_SERVER_ADDRESS;
    uint16_t port = DEFAULT_SERVE_PORT;
    if (argc > 0) port = atoi(shift(argv, argc));

    coroutine_server_run(addr, port);

    return true;
}

#ifdef WEBC_WINDOWS
/* The watcher needs fork()/exec()/waitpid(), which Windows does not have.
 * Refusing loudly beats half working: `webc serve` still runs, only the
 * auto-rebuild does not. */
bool dev_run(Command *self, const char *program_name, int argc, char **argv) {
    UNUSED(self);
    UNUSED(program_name);
    UNUSED(argc);
    UNUSED(argv);
    fprintf(stderr,
            "dev: the auto-rebuild watcher needs fork()/exec(), which Windows lacks.\n"
            "     Run `webc serve %d` instead and rebuild in another shell.\n",
            DEFAULT_SERVE_PORT);
    return false;
}
#else
bool dev_run(Command *self, const char *program_name, int argc, char **argv) {
    UNUSED(self);
    UNUSED(program_name);

    const char *addr = DEFAULT_SERVER_ADDRESS;
    uint16_t port = DEFAULT_SERVE_PORT;
    if (argc > 0) port = atoi(shift(argv, argc));

    printf("dev: watching display/ src/ css/ third_party/ webc.c nob.c ...\n");
    printf("dev: http://%s:%d/ (Ctrl+C to stop)\n", addr, port);

    pid_t server_pid = 0;
    bool dirty = true;
    bool warned = false;
    uint64_t signature = dev_watch_signature();

    for (;;) {
        uint64_t current = dev_watch_signature();
        if (current != signature) {
            signature = current;
            dirty = true;
        }
        if (dirty) {
            dev_stop_server(&server_pid);
            printf("dev: server rebuilding...\n");
            if (dev_run_build() != 0) {
                fprintf(stderr, "dev: build failed waiting for the next change...\n");
                dirty = false;
                sleep(1);
                continue;
            }
            printf("dev: build successfully\n");
            dirty = false;
        }
        if (dev_server_alive(&server_pid)) {
            sleep(1);
            continue;
        }
        Dev_Launch_Result result = dev_launch_server(&server_pid, addr, port);
        if (result == DEV_LAUNCH_OK) {
            warned = false;
        } else if (result == DEV_LAUNCH_PORT_BUSY) {
            if (!warned) {
                fprintf(stderr, "dev: port %d is already in use by another process\n", port);
                fprintf(stderr, "dev: stopping; free the port and run 'dev' again\n");
                warned = true;
            }
        }
        sleep(1);
    }
}
#endif /* WEBC_WINDOWS */

bool help_run(Command *self, const char *program_name, int argc, char **argv);

static bool primary_seed_cb(db_t *db, void *ctx) {
    (void) ctx;
	unsigned trig = SEED_ONCE;
	if (webc_dev_mode()) trig |= SEED_DEV;
	if (webc_demo_enabled()) trig |= SEED_DEMO;
	return seed_run_store(db, DB_PRIMARY, trig, SEED_OPT_NONE);
}

static bool geo_seed_cb(db_t *db, void *ctx) {
    (void) ctx;
    return seed_run_store(db, DB_GEO, SEED_ONCE, SEED_OPT_NONE);
}

static bool env_flag_enabled(const char *name) {
    const char *v = getenv(name);
    return v && v[0] && strcmp(v, "0") != 0;
}

static const char *expand_tilde_dsn(const char *dsn) {
    if (dsn && dsn[0] == '~' && (dsn[1] == '/' || dsn[1] == '\0')) {
        const char *home = getenv("HOME");
        if (home && home[0]) return temp_sprintf("%s%s", home, dsn + 1);
    }
    return dsn;
}

static const char *derive_geo_dir(const char *primary_dsn) {
    if (!primary_dsn || !primary_dsn[0]) return NULL;
    if (strncmp(primary_dsn, "mysql:", 6) == 0 ||
        strncmp(primary_dsn, "postgres:", 9) == 0) {
        return ".";
    }
    const char *slash = strrchr(primary_dsn, '/');
    const char *bslash = strrchr(primary_dsn, '\\');
    if (bslash != NULL && (slash == NULL || bslash > slash)) slash = bslash;
    if (slash && slash != primary_dsn) {
        return temp_sprintf("%.*s", (int) (slash - primary_dsn), primary_dsn);
    }
    return ".";
}

bool seed_run(Command *self, const char *program_name, int argc, char **argv) {
	UNUSED(self);
	UNUSED(program_name);

	if (argc == 0) {
#ifdef WEBC_WINDOWS
		_putenv("WEBC_DEMO=1");
#else
		setenv("WEBC_DEMO", "1", 1);
#endif
		db_t *db = db_acquire(DB_PRIMARY);
		if (!db) {
			fprintf(stderr, "seed: database unavailable (see errors above)\n");
			return false;
		}
		db_t *geo = db_acquire(DB_GEO);
		if (!geo) {
			fprintf(stderr, "seed: geo database unavailable (see errors above)\n");
			db_release(db);
			return false;
		}
		db_release(geo);
		nob_log(NOB_INFO, "seed: baseline + demo data are in place");
		db_release(db);
		return true;
	}

	const char *sub = shift(argv, argc);
	if (strcmp(sub, "list") == 0) {
		for (size_t i = 0; i < seed_count(); ++i) {
			const Seed_Spec *s = seed_at(i);
			printf("%-12s modes=0x%x src=%s\n",
				   s->name, s->modes,
				   s->source_path ? s->source_path : "(dialect sql)");
		}
		return true;
	}
	if (argc == 0) {
		fprintf(stderr, "ERROR: usage: webc seed [list | run <name> [--force] | export <name> [path] | diff <name> [path]]\n");
		return false;
	}
	const char *name = shift(argv, argc);
	const Seed_Spec *spec = seed_find(name);
	if (spec == NULL) {
		fprintf(stderr, "ERROR: unknown seed `%s`\n", name);
		return false;
	}

	if (strcmp(sub, "run") == 0) {
		unsigned opts = SEED_OPT_NONE;
		if (argc > 0 && strcmp(argv[0], "--force") == 0) {
			opts |= SEED_OPT_FORCE;
		}
		db_t *db = db_acquire_mode(*spec->store, DB_ACCESS_RW);
		if (db == NULL) {
			return false;
		}
		bool ok = sql_txn_begin(db);
		if (ok) {
			ok = seed_run_one(db, name, opts);
			if (ok) {
				ok = sql_txn_commit(db);
			} else {
				sql_txn_rollback(db);
			}
		}
		db_release(db);
		return ok;
	}
	if (strcmp(sub, "export") == 0) {
		const char *path = NULL;
		if (argc > 0) {
			path = shift(argv, argc);
		}
		db_t *db = db_acquire_mode(*spec->store, DB_ACCESS_RO);
		if (db == NULL) {
			return false;
		}
		bool ok = seed_export(db, name, path);
		db_release(db);
		return ok;
	}
	if (strcmp(sub, "diff") == 0) {
		const char *path = NULL;
		if (argc > 0) {
			path = shift(argv, argc);
		}
		db_t *db = db_acquire_mode(*spec->store, DB_ACCESS_RO);
		if (db == NULL) {
			return false;
		}
		bool has_diff = false;
		bool ok = seed_diff(db, name, path, &has_diff);
		db_release(db);
		return ok && !has_diff;
	}

	fprintf(stderr, "ERROR: unknown seed subcommand `%s`\n", sub);
	return false;
}

static Command commands[] = {
    {
        .name = "serve",
        .signature = "[port]",
        .description = "Start up the Web Server. Default port is " STR(DEFAULT_SERVE_PORT) ".",
        .run = serve_run,
    }, {
        .name = "dev",
        .signature = "[port]",
        .description = "Run the server with auto rebuild + reload on source change",
        .run = dev_run,
    }, {
        .name = "seed",
		.signature = "[list | run <name> [--force] | export <name> [path] | diff <name> [path]]",
		.description = "Run, list, export, or diff registered seed specs",
        .run = seed_run,
    }, {
        .name = "help",
        .signature = "[command]",
        .description = "Show help messages for commands",
        .run = help_run,
    }, {
        .name = "version",
        .signature = NULL,
        .description = "Show current version",
        .run = version_run,
    },
};

void usage(const char *program_name) {
    printf("Usage: %s [global-options] [command] [command-arguments]\n", program_name);
    printf("\n");
    printf("Commands:\n");
    for (size_t i = 0; i < ARRAY_LEN(commands); ++i) {
        command_describe(commands[i], program_name, 2, DESCRIPTION_SHORT);
        printf("\n");
    }
    printf("Global options (accepted before or after the command):\n");
    printf("  --debug[=topic,...]   Enable a whole-system debug session\n");
    printf("  -d[=topic,...]        Short form of --debug\n");
    printf("  --debug-session[=...] Alias of --debug\n");
    printf("  --no-debug            Disable debug from the environment\n");
    printf("Debug topics: all, session, http, sql, tr, template, build\n");
    printf("Environment: WEBC_DEBUG=1 or WEBC_DEBUG=<topics> enables the same\n");
    printf("session and is propagated to `dev` rebuilds (tt reads TT_DEBUG).\n");
    printf("\nThe default command is `"DEFAULT_COMMAND"`.\n");
}

bool help_run(Command *self, const char *program_name, int argc, char **argv) {
    UNUSED(self);
    const char *command_name = NULL;
    if (argc > 0) command_name = shift(argv, argc);

    if (command_name) {
        size_t match_count = 0;
        Command *last_match = NULL;
        for (size_t i = 0; i < ARRAY_LEN(commands); ++i) {
            if (sv_starts_with(sv_from_cstr(commands[i].name), sv_from_cstr(command_name))) {
                last_match = &commands[i];
                match_count += 1;
            }
        }
        switch (match_count) {
        case 0:
            fprintf(stderr, "ERROR: unknown command `%s`\n", command_name);
            return false;
        case 1:
            command_describe(*last_match, program_name, 0, DESCRIPTION_FULL);
            return true;
        default:
            printf("Commands matching prefix `%s`:\n", command_name);
            for (size_t i = 0; i < ARRAY_LEN(commands); ++i) {
                if (sv_starts_with(sv_from_cstr(commands[i].name), sv_from_cstr(command_name))) {
                    command_describe(commands[i], program_name, 2, DESCRIPTION_SHORT);
                    printf("\n");
                }
            }
            return true;
        }
    }

    usage(program_name);
    return true;
}

int main(int argc, char **argv) {
    // Debug-session flags are global: strip them from anywhere in argv so
    // `webc --debug serve 8080` and `webc serve 8080 --debug=all` behave the
    // same. Environment supplies defaults, explicit switches override them.
    webc_debug_init_env();
    {
        int kept = 1;
        for (int i = 1; i < argc; ++i) {
            if (debug_session_parse_arg(&webc_debug_session, argv[i])) continue;
            argv[kept++] = argv[i];
        }
        argc = kept;
    }
    // Winsock has to be up before the first socket call (the serve port
    // probe, TLS, audit's getpeername). POSIX needs no equivalent.
    if (we_net_init() != 0) {
        fprintf(stderr, "ERROR: could not initialize the network layer\n");
        return 1;
    }
    // Resolution order: see WEBC_DEFAULT_DSN above (documented once).
    const char *default_sql = getenv("WEBC_DEFAULT_SQL");
    const char *webc_db     = getenv("WEBC_DB");
    const char *webc_conn   = getenv("WEBC_CONNECTION_STRING");
    const char *dsn = WEBC_DEFAULT_DSN;
    if (webc_db && webc_db[0]) {
        dsn = webc_db;
    } else if (webc_conn && webc_conn[0]) {
        dsn = webc_conn;
    }

    dsn = expand_tilde_dsn(dsn);
    const char *geo_env = getenv("WEBC_GEO_DB");
    const char *geo_dsn = NULL;
    if (geo_env && geo_env[0]) {
        geo_dsn = expand_tilde_dsn(geo_env);
    } else {
        const char *geo_dir = derive_geo_dir(dsn);
        if (geo_dir && geo_dir[0]) geo_dsn = temp_sprintf("%s/geo.db", geo_dir);
    }
    WEBC_TRACE_MIGRATION_QUERIES = getenv("WEBC_TRACE_MIGRATION_QUERIES") != NULL;

    DB_PRIMARY = db_register(&(Db_Spec) {
        .name           = "primary",
        .dsn            = dsn,
        .default_sql    = default_sql,
        .mig_prefix     = "",
        .pooled         = true,
        .prepare_layout = true,
        .default_access = DB_ACCESS_RW,
        .on_mismatch    = env_flag_enabled("WEBC_ALLOW_REBUILD")
                          ? DB_MISMATCH_REBUILD_BACKUP
                          : DB_MISMATCH_ABORT,
        .seed           = primary_seed_cb,
    });

    DB_GEO = db_register(&(Db_Spec) {
        .name           = "geo",
        .dsn            = geo_dsn,
        .default_sql    = default_sql,
        .mig_prefix     = "geo/",
        .pooled         = true,
        .prepare_layout = false,
        .default_access = DB_ACCESS_RO,
        .on_mismatch    = DB_MISMATCH_ABORT,
        .seed           = geo_seed_cb,
    });

    const char *program_name = shift(argv, argc);
    const char *command_name = DEFAULT_COMMAND;
    if (argc > 0) command_name = shift(argv, argc);

    if (strcmp(command_name, "--help") == 0 ||
        strcmp(command_name, "-h") == 0) {
        command_name = "help";
    }

    // Propagate the resolved session to children (`dev` runs nob -> tt and
    // relaunches webc serve, so both must inherit the same switches).
    webc_debug_export_env();
    if (webc_debug_enabled(WEBC_DEBUG_TOPIC_SESSION
                           | WEBC_DEBUG_TOPIC_BUILD)) {
        webc_debug_log("session command=%s topics=%s db=%s default_sql=%s",
                       command_name, webc_debug_spec(),
                       (dsn && dsn[0]) ? dsn : "(none)",
                       (default_sql && default_sql[0]) ? default_sql : "(none)");
    }

    for (size_t i = 0; i < ARRAY_LEN(commands); ++i) {
        if (strcmp(commands[i].name, command_name) == 0) {
            if (!commands[i].run(&commands[i], program_name, argc, argv)) return 1;
            return 0;
        }
    }

    fprintf(stderr, "ERROR: unknown command `%s`\n", command_name);
    return 1;
}

