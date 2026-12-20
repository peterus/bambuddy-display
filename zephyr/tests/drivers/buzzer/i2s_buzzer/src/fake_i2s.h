/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_I2S_H_
#define FAKE_I2S_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Left-channel samples recorded per test, at 16 kHz */
#define FAKE_I2S_CAPTURE_SAMPLES 32000

struct fake_i2s_stats {
	int starts;
	int drops;
	int prepares;
	int underruns;
	/* Samples played that were not 0 while the amplifier was disabled */
	int unmuted_violations;
	/* Index in the recording of the first sample played with the amplifier enabled */
	bool amp_seen;
	size_t amp_on_index;
	/* Times a played sample found the amplifier disabled after an enabled one */
	int amp_drops;
	bool running;
	size_t captured;
	int16_t capture[FAKE_I2S_CAPTURE_SAMPLES];
};

extern struct fake_i2s_stats fake_i2s;

/* Clears the statistics and the recording */
void fake_i2s_reset(void);

/* The next i2s_write() fails as after an underrun (state ERROR) */
void fake_i2s_fail_next_write(void);

#endif /* FAKE_I2S_H_ */
