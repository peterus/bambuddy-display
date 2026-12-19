/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef EMUL_CROWPANEL_ADVANCE_STC8_H_
#define EMUL_CROWPANEL_ADVANCE_STC8_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/drivers/emul.h>

#define STC8_EMUL_LOG_SIZE 128

/** One command written to the emulated board controller. */
struct stc8_emul_entry {
	uint8_t cmd;
	/** false if the emulator did not acknowledge it */
	bool acked;
	int64_t uptime_ms;
};

/** Forget all recorded commands. */
void stc8_emul_clear(const struct emul *target);

/**
 * Acknowledge the next @p skip transfers, then refuse to acknowledge the
 * @p count transfers after them.
 */
void stc8_emul_nak(const struct emul *target, unsigned int skip, unsigned int count);

/** Number of recorded commands. */
size_t stc8_emul_count(const struct emul *target);

/** Recorded command @p idx (0 is the oldest). */
const struct stc8_emul_entry *stc8_emul_entry(const struct emul *target, size_t idx);

/**
 * Number of transfers that were not exactly one single-byte write with a
 * stop condition, the only thing the controller understands.
 */
unsigned int stc8_emul_malformed(const struct emul *target);

#endif /* EMUL_CROWPANEL_ADVANCE_STC8_H_ */
