#pragma once

#include "btstack.h"
#include "classic/btstack_sbc_bluedroid.h"
#include "pico/async_context.h"
#include "pico/cyw43_arch.h"

#include "pwm_audio.h"

/** Bluetooth A2DP sink (SBC), received audio is played via pwm_audio. Pairing without pin ("just works", legacy pin 0000) */
struct bt_audio_sink {
	static bt_audio_sink &Default() { static bt_audio_sink s; return s; }

	// call once after cyw43_arch_init(), name may contain 00:00:00:00:00:00 which gets replaced by the bt address
	void init(const char *local_name = "MontiHatGeburtstag") {
		name = local_name;
		async_context_execute_sync(cyw43_arch_async_context(), [](void *p) -> uint32_t {
			static_cast<bt_audio_sink *>(p)->setup();
			return 0;
		}, this);
	}
	bool connected() const { return cid != 0; }

private:
	const char *name{};
	uint8_t sdp_buf[150]{};
	uint8_t codec_caps[4]{0xff, 0xff, 2, 53}; // all sbc modes, bitpool 2..53
	uint8_t codec_cfg[4]{};
	btstack_packet_callback_registration_t hci_cb{};
	btstack_sbc_decoder_bluedroid_t sbc_ctx{};
	const btstack_sbc_decoder_t *sbc{};
	volatile uint16_t cid{};
	int hz{44100};

	void setup() {
		l2cap_init();
		sdp_init();
		a2dp_sink_init();
		a2dp_sink_register_packet_handler(&a2dp_handler);
		a2dp_sink_register_media_handler(&media_handler);
		a2dp_sink_create_stream_endpoint(AVDTP_AUDIO, AVDTP_CODEC_SBC, codec_caps, sizeof(codec_caps), codec_cfg, sizeof(codec_cfg));
		a2dp_sink_create_sdp_record(sdp_buf, sdp_create_service_record_handle(), AVDTP_SINK_FEATURE_MASK_SPEAKER, nullptr, nullptr);
		sdp_register_service(sdp_buf);

		gap_set_local_name(name);
		gap_set_class_of_device(0x200414); // service audio, major audio/video, minor loudspeaker
		gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
		gap_ssp_set_auto_accept(1);
		gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_ROLE_SWITCH | LM_LINK_POLICY_ENABLE_SNIFF_MODE);
		gap_set_allow_role_switch(true);
		gap_discoverable_control(1);

		hci_cb.callback = &hci_handler;
		hci_add_event_handler(&hci_cb);
		hci_power_control(HCI_POWER_ON);
	}

	static void hci_handler(uint8_t type, uint16_t, uint8_t *packet, uint16_t) {
		if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_PIN_CODE_REQUEST)
			return;
		bd_addr_t addr;
		hci_event_pin_code_request_get_bd_addr(packet, addr);
		gap_pin_code_response(addr, "0000");
	}

	static void a2dp_handler(uint8_t type, uint16_t, uint8_t *packet, uint16_t) {
		if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META)
			return;
		bt_audio_sink &s = Default();
		pwm_audio &audio = pwm_audio::Default();
		switch (hci_event_a2dp_meta_get_subevent_code(packet)) {
		case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION:
			s.hz = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet);
			break;
		case A2DP_SUBEVENT_STREAM_ESTABLISHED:
			if (a2dp_subevent_stream_established_get_status(packet) == ERROR_CODE_SUCCESS)
				s.cid = a2dp_subevent_stream_established_get_a2dp_cid(packet);
			break;
		case A2DP_SUBEVENT_STREAM_STARTED:
			s.sbc = btstack_sbc_decoder_bluedroid_init_instance(&s.sbc_ctx);
			s.sbc->configure(&s.sbc_ctx, SBC_MODE_STANDARD, &pcm_handler, nullptr);
			audio.stream_begin(s.hz);
			break;
		case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
			s.cid = 0;
			[[fallthrough]];
		case A2DP_SUBEVENT_STREAM_SUSPENDED:
		case A2DP_SUBEVENT_STREAM_RELEASED:
			s.sbc = nullptr;
			if (audio.streaming())
				audio.stream_end();
			break;
		}
	}

	static void media_handler(uint8_t, uint8_t *packet, uint16_t size) {
		constexpr int HEADER{12 + 1}; // rtp header + sbc header
		bt_audio_sink &s = Default();
		if (s.sbc && size > HEADER)
			s.sbc->decode_signed_16(&s.sbc_ctx, 0, packet + HEADER, size - HEADER);
	}

	static void pcm_handler(int16_t *data, int frames, int channels, int, void *) {
		pwm_audio::Default().stream_write(data, frames, channels);
	}
};
