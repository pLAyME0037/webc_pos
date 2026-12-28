#include "seed.h"

const Seed_Spec seed_spec_baseline = {
	.name = "baseline",
	.store = &DB_PRIMARY,
	.modes = SEED_ONCE | SEED_CLI,
	.gate = SEED_GATE_EMPTY_SQL,
	.gate_arg = "SELECT COUNT(*) FROM currencies;",
};
