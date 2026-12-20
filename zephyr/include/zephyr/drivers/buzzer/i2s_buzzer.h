/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_BUZZER_I2S_BUZZER_H_
#define ZEPHYR_INCLUDE_DRIVERS_BUZZER_I2S_BUZZER_H_

/**
 * @brief Speaker on an I2S amplifier (i2s-buzzer), diagnostic extensions
 * @defgroup buzzer_interface_i2s I2S speaker diagnostics
 * @ingroup buzzer_interface
 *
 * Calls beyond the buzzer API for measuring a speaker: tones at an absolute
 * level, the sample rate and the stream statistics. They take an
 * i2s-buzzer device only.
 * @{
 */

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Lowest level of buzzer_i2s_tone_level(), in tenths of a dB below full scale. */
#define BUZZER_I2S_LEVEL_MIN_DB10 (-900)

/** Stream statistics since boot or the last buzzer_i2s_reset_stats(). */
struct buzzer_i2s_stats {
	/** Streams started (a pattern with short gaps is one stream). */
	uint32_t streams;
	/** Blocks written to the I2S controller. */
	uint32_t blocks;
	/** Writes refused because the controller ran out of blocks (underrun). */
	uint32_t underruns;
	/** Streams restarted after an underrun. */
	uint32_t restarts;
	/** Streams ended by an error other than one recovered underrun. */
	uint32_t errors;
	/**
	 * Fewest blocks queued ahead of a block being filled, over the streams
	 * since the reset (UINT32_MAX: none yet). CONFIG_BUZZER_I2S_BLOCK_COUNT
	 * - 1 when the feeder always waited for a free block; 0 means the
	 * controller was about to run dry.
	 */
	uint32_t min_queued;
	/** Longest time a block took to synthesize, in microseconds. */
	uint32_t max_fill_us;
	/** Sample rate of the stream in Hz. */
	uint32_t sample_rate;
	/** A stream is running now. */
	bool streaming;
};

/**
 * @brief Play a tone at an absolute level, independent of the volume.
 *
 * Like buzzer_tone(), but the peak is @p level_db10 tenths of a dB relative
 * to full scale (0 is full scale, -60 is -6 dBFS), not the volume below
 * max-amplitude. Levels above max-amplitude play at max-amplitude, the
 * limit of the amplifier and speaker. The next buzzer_tone() or
 * buzzer_beep() plays at the volume again.
 *
 * @param dev i2s-buzzer device.
 * @param freq_hz Frequency in Hz (BUZZER_FREQ_REST: stop).
 * @param duration_ms Duration in ms, or BUZZER_DURATION_FOREVER.
 * @param level_db10 Level, BUZZER_I2S_LEVEL_MIN_DB10 .. 0.
 *
 * @retval 0 If successful.
 * @retval -EINVAL If the level is out of range.
 */
int buzzer_i2s_tone_level(const struct device *dev, uint32_t freq_hz, uint32_t duration_ms,
			  int16_t level_db10);

/**
 * @brief Change the sample rate of the stream.
 *
 * Only while no stream runs; the next stream plays at the new rate.
 *
 * @param dev i2s-buzzer device.
 * @param rate Sample rate in Hz, 8000 .. 96000.
 *
 * @retval 0 If successful.
 * @retval -EBUSY If a stream runs.
 * @retval -EINVAL If the rate is out of range or the hold time
 *         (CONFIG_BUZZER_I2S_HOLD_MS) does not outlast the queue at it.
 * @retval -errno If the I2S controller refused the configuration (the old
 *         rate is restored).
 */
int buzzer_i2s_set_sample_rate(const struct device *dev, uint32_t rate);

/**
 * @brief Read the stream statistics.
 *
 * @param dev i2s-buzzer device.
 * @param stats Filled with the statistics.
 */
void buzzer_i2s_get_stats(const struct device *dev, struct buzzer_i2s_stats *stats);

/**
 * @brief Clear the stream statistics.
 *
 * @param dev i2s-buzzer device.
 */
void buzzer_i2s_reset_stats(const struct device *dev);

#ifdef __cplusplus
}
#endif

/** @} */

#endif /* ZEPHYR_INCLUDE_DRIVERS_BUZZER_I2S_BUZZER_H_ */
