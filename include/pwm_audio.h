#pragma once

#include <algorithm>
#include <span>
#include <cstdint>

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/pwm.h"

#include "FreeRTOS.h"
#include "task.h"

// header only: include in exactly one translation unit
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

// sounds embedded via add_sounds_library(), symbol name = file name without extension
#define DECLARE_SOUND(name) extern "C" const uint8_t name[], name##_end[];
#define SOUND(name) std::span<const uint8_t>{name, name##_end}

/** Mono mp3 playback via pwm on PIN (10 bit, ~146 kHz carrier @150 MHz), fed by 2 ping-pong dma channels */
struct pwm_audio {
	static constexpr uint PIN{0};
	static constexpr int FILTER_PIN{1}; // gpio used as rc filter tie point, set to high impedance (-1 to disable)
	static constexpr uint16_t WRAP{1023};
	static constexpr int BUF_LEN{1152 * 2};
	static constexpr uint32_t START{1u << 2}, STOP{1u << 3};

	static pwm_audio &Default() { static pwm_audio a; return a; }

	void play(std::span<const uint8_t> mp3) {
		next = mp3;
		xTaskNotify(task, START, eSetBits);
	}
	void play(std::span<const uint8_t> mp3, float vol) { set_volume(vol); play(mp3); }
	// 0..1, applied immediately (also during playback)
	void set_volume(float vol) { volume = int(std::clamp(vol, 0.f, 1.f) * 256); }
	float get_volume() const { return volume / 256.f; }
	void stop() { xTaskNotify(task, STOP, eSetBits); }
	bool playing() const { return active; }

private:
	uint slice{pwm_gpio_to_slice_num(PIN)};
	int ch[2]{};
	int timer{};
	TaskHandle_t task{};
	alignas(4) uint16_t buf[2][BUF_LEN]{};

	std::span<const uint8_t> next, mp3;
	volatile int volume{256};
	size_t pos{};
	mp3dec_t dec{};
	mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME]{};
	int pcm_pos{}, pcm_len{}, hz{};
	int last{-1};
	volatile bool active{};

	pwm_audio() {
		gpio_set_function(PIN, GPIO_FUNC_PWM);
		pwm_config c = pwm_get_default_config();
		pwm_config_set_wrap(&c, WRAP);
		pwm_init(slice, &c, true);
		pwm_set_gpio_level(PIN, WRAP / 2);
		if constexpr (FILTER_PIN >= 0) {
			gpio_set_function(FILTER_PIN, GPIO_FUNC_NULL); // also clears pad isolation
			gpio_disable_pulls(FILTER_PIN);
			gpio_set_input_enabled(FILTER_PIN, false);
		}

		timer = dma_claim_unused_timer(true);
		for (int i: {0, 1}) {
			ch[i] = dma_claim_unused_channel(true);
			dma_channel_set_irq0_enabled(ch[i], true);
		}
		irq_add_shared_handler(DMA_IRQ_0, dma_irq, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
		irq_set_enabled(DMA_IRQ_0, true);
		xTaskCreate(task_fn, "pwm_audio", 5 * 1024, /* minimp3 needs ~16k stack */ this, tskIDLE_PRIORITY + 5, &task);
	}

	static void dma_irq() {
		pwm_audio &a = Default();
		BaseType_t woken = pdFALSE;
		for (int i: {0, 1}) {
			if (!dma_channel_get_irq0_status(a.ch[i]))
				continue;
			dma_channel_acknowledge_irq0(a.ch[i]);
			dma_channel_set_read_addr(a.ch[i], a.buf[i], false);
			xTaskNotifyFromISR(a.task, 1u << i, eSetBits, &woken);
		}
		portYIELD_FROM_ISR(woken);
	}

	static void task_fn(void *p) {
		pwm_audio &a = *static_cast<pwm_audio *>(p);
		for (;;) {
			uint32_t bits{};
			xTaskNotifyWait(0, ~0u, &bits, portMAX_DELAY);
			if (bits & (START | STOP))
				a.halt();
			if (bits & START) {
				a.start();
				continue;
			}
			for (int i: {0, 1}) {
				if (!(bits & (1u << i)) || !a.active)
					continue;
				if (a.last == i)
					a.halt();
				else if (a.last < 0)
					a.refill(i);
			}
		}
	}

	void halt() {
		uint32_t mask = 1u << ch[0] | 1u << ch[1];
		for (int c: ch) // disable first so abort does not trigger the chained channel
			hw_clear_bits(&dma_hw->ch[c].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
		dma_hw->abort = mask;
		while (dma_hw->abort & mask) tight_loop_contents();
		dma_channel_acknowledge_irq0(ch[0]);
		dma_channel_acknowledge_irq0(ch[1]);
		pwm_set_gpio_level(PIN, WRAP / 2);
		active = false;
	}

	void start() {
		mp3 = next;
		pos = (mp3.size() > 10 && mp3[0] == 'I' && mp3[1] == 'D' && mp3[2] == '3') ?
		      10 + (mp3[6] << 21 | mp3[7] << 14 | mp3[8] << 7 | mp3[9]) : 0;
		mp3dec_init(&dec);
		pcm_pos = pcm_len = hz = 0;
		last = -1;
		if (!decode_frame())
			return;
		for (int i: {0, 1}) {
			dma_channel_config c = dma_channel_get_default_config(ch[i]);
			channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
			channel_config_set_dreq(&c, dma_get_timer_dreq(timer));
			channel_config_set_chain_to(&c, ch[i ^ 1]);
			dma_channel_configure(ch[i], &c, &pwm_hw->slice[slice].cc, buf[i], BUF_LEN, false);
		}
		active = true;
		refill(0);
		if (last < 0)
			refill(1);
		dma_channel_start(ch[0]);
	}

	void refill(int i) {
		if (fill(buf[i]))
			return;
		last = i;
		hw_write_masked(&dma_hw->ch[ch[i]].al1_ctrl, uint(ch[i]) << DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB, DMA_CH0_CTRL_TRIG_CHAIN_TO_BITS);
	}

	bool fill(uint16_t *dst) {
		const int vol = volume;
		for (int i = 0; i < BUF_LEN; ++i) {
			if (pcm_pos == pcm_len && !decode_frame()) {
				for (; i < BUF_LEN; ++i)
					dst[i] = WRAP / 2;
				return false;
			}
			dst[i] = uint16_t(((pcm[pcm_pos++] * vol >> 8) + 32768) >> 6);
		}
		return true;
	}

	bool decode_frame() {
		mp3dec_frame_info_t info;
		do {
			if (pos >= mp3.size())
				return false;
			pcm_len = mp3dec_decode_frame(&dec, mp3.data() + pos, int(mp3.size() - pos), pcm, &info);
			if (info.frame_bytes == 0)
				return false;
			pos += info.frame_bytes;
		} while (pcm_len == 0);
		if (info.channels == 2)
			for (int i = 0; i < pcm_len; ++i)
				pcm[i] = mp3d_sample_t((pcm[2 * i] + pcm[2 * i + 1]) / 2);
		if (info.hz != hz) {
			hz = info.hz;
			dma_timer_set_fraction(timer, 1, uint16_t((clock_get_hz(clk_sys) + hz / 2) / hz));
		}
		pcm_pos = 0;
		return true;
	}
};
