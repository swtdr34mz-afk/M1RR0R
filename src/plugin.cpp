// M1RR0R - your Android phone as a source in OBS, over the USB cable.
// The phone side is the server of scrcpy (Genymobile, Apache 2.0); this file starts it, decodes its video and hands
// the pictures to OBS. Protocol: scrcpy v5.2 (SCRCPY_VERSION must match the server file in data/).
#include "adb.hpp"
#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/platform.h>
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <random>
#include <thread>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
}

#ifndef M1RR0R_VERSION
#define M1RR0R_VERSION "dev"
#endif
#define SCRCPY_VERSION "5.2"
#define LOG(level, fmt, ...) blog(level, "[M1RR0R] " fmt, ##__VA_ARGS__)

extern "C" void os_set_thread_name(const char *name); // util/threading.h is made for MSVC only on Windows

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("M1RR0R", "en-US")
MODULE_EXPORT const char *obs_module_description(void)
{
	return "Your Android phone as a source, over the USB cable";
}

namespace {

uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }

std::string moduleFile(const char *name)
{
	char *p = obs_module_file(name);
	std::string s = p ? p : "";
	bfree(p);
	return s;
}

uint16_t adbPort()
{
	const char *e = getenv("ANDROID_ADB_SERVER_PORT"); // the same switch adb itself uses
	int v = e ? atoi(e) : 0;
	return v > 0 && v < 65536 ? (uint16_t)v : 5037;
}

std::string adbPath()
{
#ifdef _WIN32
	return moduleFile("adb/adb.exe");
#else
	return "adb";
#endif
}

struct Settings {
	std::string serial;
	int maxSize = 0, fps = 60, mbit = 16;
	bool audio = false, touches = false, awake = true, hints = true, onlyVisible = false;

	static Settings from(obs_data_t *d)
	{
		Settings s;
		s.serial = obs_data_get_string(d, "phone");
		s.maxSize = (int)obs_data_get_int(d, "max_size");
		s.fps = (int)obs_data_get_int(d, "fps");
		s.mbit = (int)obs_data_get_int(d, "mbit");
		s.audio = obs_data_get_bool(d, "audio");
		s.touches = obs_data_get_bool(d, "touches");
		s.awake = obs_data_get_bool(d, "awake");
		s.hints = obs_data_get_bool(d, "hints");
		s.onlyVisible = obs_data_get_bool(d, "only_visible");
		return s;
	}
	// what needs a new connection to the phone
	bool sameStream(const Settings &o) const
	{
		return serial == o.serial && maxSize == o.maxSize && fps == o.fps && mbit == o.mbit && audio == o.audio &&
		       touches == o.touches && awake == o.awake;
	}
};

class Decoder {
public:
	Decoder()
	{
		ctx_ = avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_H264));
		ctx_->flags |= AV_CODEC_FLAG_LOW_DELAY;
		ctx_->thread_type = FF_THREAD_SLICE; // frame threads would add delay
		ctx_->thread_count = 4;
		ok_ = avcodec_open2(ctx_, nullptr, nullptr) == 0;
		frame_ = av_frame_alloc();
		packet_ = av_packet_alloc();
	}
	~Decoder()
	{
		av_packet_free(&packet_);
		av_frame_free(&frame_);
		avcodec_free_context(&ctx_);
	}
	template<class F> void feed(std::vector<uint8_t> &data, F &&onFrame)
	{
		if (!ok_)
			return;
		size_t n = data.size();
		data.resize(n + AV_INPUT_BUFFER_PADDING_SIZE, 0);
		packet_->data = data.data();
		packet_->size = (int)n;
		if (avcodec_send_packet(ctx_, packet_) == 0)
			while (avcodec_receive_frame(ctx_, frame_) == 0)
				onFrame(frame_);
		av_packet_unref(packet_);
	}

private:
	AVCodecContext *ctx_;
	AVFrame *frame_;
	AVPacket *packet_;
	bool ok_;
};

enum class State { Plug, Allow, Chosen, Connecting, NoAdb, Failed, Live };
const char *const kStateText[] = {"State.Plug", "State.Allow", "State.Chosen", "State.Connecting", "State.NoAdb", "State.Failed", "State.Live"};
const char *const kStateCard[] = {"plug", "allow", "chosen", "connecting", "failed", "failed", nullptr};

class Mirror {
public:
	Mirror(obs_data_t *settings, obs_source_t *source) : source_(source), set_(Settings::from(settings))
	{
		width_ = (uint32_t)std::clamp<long long>(obs_data_get_int(settings, "last_width"), 0, 8192);
		height_ = (uint32_t)std::clamp<long long>(obs_data_get_int(settings, "last_height"), 0, 8192);
		if (width_ < 64 || height_ < 64) {
			width_ = 1080;
			height_ = 2400;
		}
		obs_source_set_async_unbuffered(source, true); // show each picture at once
		obs_source_set_audio_active(source, set_.audio);
		thread_ = std::thread([this] { run(); });
	}
	~Mirror()
	{
		quit_ = true;
		drop();
		thread_.join();
	}

	void update(obs_data_t *d)
	{
		Settings n = Settings::from(d);
		bool restart;
		{
			std::lock_guard<std::mutex> l(m_);
			restart = !n.sameStream(set_);
			set_ = n;
			cardShown_ = -1;
		}
		obs_source_set_audio_active(source_, n.audio);
		if (restart)
			drop();
		else
			wake();
	}
	void save(obs_data_t *d)
	{
		std::lock_guard<std::mutex> l(m_);
		obs_data_set_int(d, "last_width", width_);
		obs_data_set_int(d, "last_height", height_);
	}
	void visible(bool on)
	{
		visible_ = on;
		if (!on && settings().onlyVisible)
			drop();
		else
			wake();
	}
	void refreshDialog() { obs_source_update_properties(source_); }
	std::string status()
	{
		std::lock_guard<std::mutex> l(m_);
		std::string s = obs_module_text(kStateText[(int)state_]);
		if (state_ == State::Live)
			s += " " + phone_ + ", " + std::to_string(width_) + " x " + std::to_string(height_);
		if (state_ == State::Failed && !error_.empty())
			s += " (" + error_ + ")";
		return s;
	}

private:
	using Clock = std::chrono::steady_clock;
	struct Session {
		adb::Socket shell, video, audio;
	};

	Settings settings()
	{
		std::lock_guard<std::mutex> l(m_);
		return set_;
	}
	void wake()
	{
		{
			std::lock_guard<std::mutex> l(m_);
			poke_ = true;
		}
		cv_.notify_all();
	}
	// end the running connection; the loop opens a new one
	void drop()
	{
		{
			std::lock_guard<std::mutex> l(m_);
			dropped_ = true;
			if (session_) {
				session_->video.abort();
				session_->audio.abort();
				session_->shell.abort();
			}
		}
		wake();
	}
	void sleepMs(int ms)
	{
		std::unique_lock<std::mutex> l(m_);
		cv_.wait_for(l, std::chrono::milliseconds(ms), [this] { return quit_ || poke_; });
		poke_ = false;
	}
	void setState(State s, const std::string &err = "")
	{
		std::lock_guard<std::mutex> l(m_);
		if (s != state_)
			LOG(LOG_INFO, "%s%s%s", kStateCard[(int)s] ? kStateCard[(int)s] : "live", err.empty() ? "" : ": ", err.c_str());
		state_ = s;
		error_ = err;
	}

	// A hint instead of the phone picture, in the size of the last picture so nothing moves in the scene.
	void showCard(State s)
	{
		// a short drop-out (loose cable) keeps the last picture
		if (hadPicture_ && Clock::now() - lastLive_ < std::chrono::seconds(4))
			return;
		hadPicture_ = false;
		uint32_t w, h;
		{
			std::lock_guard<std::mutex> l(m_);
			if (cardShown_ == (int)s)
				return;
			cardShown_ = (int)s;
			w = width_;
			h = height_;
		}
		const char *name = kStateCard[(int)s];
		if (!name || !settings().hints) {
			obs_source_output_video(source_, nullptr);
			return;
		}
		std::string lang = strncmp(obs_get_locale(), "de", 2) == 0 ? "de" : "en";
		std::string file = moduleFile(("cards/" + std::string(name) + "-" + lang + ".png").c_str());
		enum gs_color_format fmt = GS_UNKNOWN;
		uint32_t cw = 0, ch = 0;
		uint8_t *px = file.empty() ? nullptr : gs_create_texture_file_data(file.c_str(), &fmt, &cw, &ch);
		if (!px || !cw || !ch || (fmt != GS_BGRA && fmt != GS_RGBA && fmt != GS_BGRX)) {
			bfree(px);
			obs_source_output_video(source_, nullptr);
			return;
		}
		// fit into w x h, the rest in the card's corner colour; area average, so small text stays clean
		std::vector<uint32_t> out((size_t)w * h, *(const uint32_t *)px);
		double k = std::min((double)w / cw, (double)h / ch);
		uint32_t dw = std::max(1u, (uint32_t)(cw * k)), dh = std::max(1u, (uint32_t)(ch * k));
		uint32_t ox = (w - std::min(w, dw)) / 2, oy = (h - std::min(h, dh)) / 2;
		for (uint32_t y = 0; y < dh && y + oy < h; y++) {
			uint32_t y0 = (uint32_t)((uint64_t)y * ch / dh), y1 = std::max(y0 + 1, (uint32_t)((uint64_t)(y + 1) * ch / dh));
			for (uint32_t x = 0; x < dw && x + ox < w; x++) {
				uint32_t x0 = (uint32_t)((uint64_t)x * cw / dw), x1 = std::max(x0 + 1, (uint32_t)((uint64_t)(x + 1) * cw / dw));
				uint32_t sum[4] = {}, n = 0;
				for (uint32_t v = y0; v < y1 && v < ch; v++)
					for (uint32_t u = x0; u < x1 && u < cw; u++, n++)
						for (int c = 0; c < 4; c++)
							sum[c] += px[((size_t)v * cw + u) * 4 + c];
				uint8_t *o = (uint8_t *)&out[(size_t)(y + oy) * w + x + ox];
				for (int c = 0; c < 4; c++)
					o[c] = (uint8_t)(sum[c] / std::max(1u, n));
			}
		}
		bfree(px);
		struct obs_source_frame f = {};
		f.data[0] = (uint8_t *)out.data();
		f.linesize[0] = w * 4;
		f.width = w;
		f.height = h;
		f.format = fmt == GS_RGBA ? VIDEO_FORMAT_RGBA : VIDEO_FORMAT_BGRA;
		f.full_range = true;
		f.timestamp = os_gettime_ns();
		obs_source_output_video(source_, &f);
	}

	void showFrame(const AVFrame *a)
	{
		enum video_format fmt = a->format == AV_PIX_FMT_YUV420P || a->format == AV_PIX_FMT_YUVJ420P ? VIDEO_FORMAT_I420 : VIDEO_FORMAT_NONE;
		if (fmt == VIDEO_FORMAT_NONE)
			return;
		struct obs_source_frame f = {};
		for (int i = 0; i < 3; i++) {
			f.data[i] = a->data[i];
			f.linesize[i] = (uint32_t)a->linesize[i];
		}
		f.width = (uint32_t)a->width;
		f.height = (uint32_t)a->height;
		f.format = fmt;
		f.timestamp = os_gettime_ns();
		f.full_range = a->color_range == AVCOL_RANGE_JPEG;
		// Android says which matrix it used; without a word it is BT.601
		enum video_colorspace cs = a->colorspace == AVCOL_SPC_BT709 ? VIDEO_CS_709 : VIDEO_CS_601;
		video_format_get_parameters_for_format(cs, f.full_range ? VIDEO_RANGE_FULL : VIDEO_RANGE_PARTIAL, fmt, f.color_matrix,
						       f.color_range_min, f.color_range_max);
		obs_source_output_video(source_, &f);
		lastLive_ = Clock::now();
		hadPicture_ = true;
		bool live;
		{
			std::lock_guard<std::mutex> l(m_);
			cardShown_ = -1;
			width_ = f.width;
			height_ = f.height;
			live = state_ == State::Live;
		}
		if (!live)
			setState(State::Live);
	}

	void run()
	{
		os_set_thread_name("M1RR0R");
		int failures = 0;
		while (!quit_) {
			{
				std::lock_guard<std::mutex> l(m_);
				dropped_ = false;
			}
			Settings s = settings();
			if (s.onlyVisible && !visible_) {
				sleepMs(1000);
				continue;
			}
			std::vector<adb::Device> list;
			if (!client_.devices(list)) {
				if (!client_.ensureServer()) {
					setState(State::NoAdb);
					showCard(State::NoAdb);
					sleepMs(3000);
				}
				continue;
			}
			const adb::Device *d = adb::pick(list, s.serial);
			State st = !d                             ? (s.serial.empty() ? State::Plug : State::Chosen)
				   : d->state == "unauthorized"   ? State::Allow
				   : d->state != "device"         ? State::Connecting
								  : State::Live;
			if (st != State::Live) {
				setState(st);
				showCard(st);
				failures = 0;
				sleepMs(1000);
				continue;
			}
			if (failures == 0) {
				setState(State::Connecting);
				showCard(State::Connecting);
			}
			std::string err;
			bool played = stream(*d, s, err);
			if (quit_)
				break;
			bool wanted;
			{
				std::lock_guard<std::mutex> l(m_);
				wanted = dropped_;
			}
			if (played || wanted) {
				failures = 0;
				// old picture stays up to 4 s, then the hint comes
				if (!wanted)
					sleepMs(500);
				continue;
			}
			if (++failures >= 2) {
				setState(State::Failed, err);
				showCard(State::Failed);
			}
			LOG(LOG_WARNING, "could not show %s: %s", d->label().c_str(), err.c_str());
			sleepMs(std::min(1000 * failures, 5000));
		}
		obs_source_output_video(source_, nullptr);
	}

	// One connection, until it ends. True: there was a picture.
	bool stream(const adb::Device &d, const Settings &s, std::string &err)
	{
		char scid[9];
		snprintf(scid, sizeof scid, "%08x", (unsigned)(rng_() & 0x7fffffff));
		std::string remote = std::string("/data/local/tmp/m1rr0r-") + scid + ".jar";
		auto ses = std::make_shared<Session>();
		{
			std::lock_guard<std::mutex> l(m_);
			if (dropped_ || quit_)
				return false;
			session_ = ses;
		}
		struct Detach {
			Mirror *m;
			~Detach()
			{
				std::lock_guard<std::mutex> l(m->m_);
				m->session_.reset();
			}
		} detach{this};

		if (!client_.push(ses->shell, d.serial, moduleFile("scrcpy-server"), remote, &err))
			return false;
		std::string cmd = "shell:CLASSPATH=" + remote + " app_process / com.genymobile.scrcpy.Server " SCRCPY_VERSION " scid=" + scid +
				  " log_level=info tunnel_forward=true control=false video_codec=h264 downsize_on_error=true" +
				  " video_bit_rate=" + std::to_string(s.mbit * 1000000) + " max_fps=" + std::to_string(s.fps) +
				  (s.maxSize ? " max_size=" + std::to_string(s.maxSize) : "") + (s.audio ? " audio_codec=raw" : " audio=false") +
				  (s.touches ? " show_touches=true" : "") + (s.awake ? " stay_awake=true" : "");
		if (!client_.openService(ses->shell, d.serial, cmd, &err))
			return false;

		// what the phone side says goes to the OBS log
		std::atomic<bool> ended{false};
		std::string lastError;
		std::thread logger([&] {
			std::string line;
			char buf[512];
			int n;
			while ((n = ses->shell.recvSome(buf, sizeof buf)) > 0)
				for (int i = 0; i < n; i++) {
					if (buf[i] == '\n' || line.size() > 400) {
						LOG(LOG_INFO, "phone: %s", line.c_str());
						if (line.find("ERROR:") != std::string::npos && lastError.empty())
							lastError = line.substr(line.find("ERROR:") + 6);
						line.clear();
					} else if (buf[i] != '\r')
						line += buf[i];
				}
			ended = true;
			ses->video.abort();
			ses->audio.abort();
		});

		bool played = false;
		std::thread audio;
		std::string service = std::string("localabstract:scrcpy_") + scid;
		uint8_t dummy;
		bool up = false;
		for (int i = 0; i < 100 && !up && !ended && !quit_; i++) { // the phone needs a moment to start it
			up = client_.openService(ses->video, d.serial, service, &err) && ses->video.recvAll(&dummy, 1, 5000);
			if (!up)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		if (up && s.audio)
			up = client_.openService(ses->audio, d.serial, service, &err);
		if (up) {
			char name[64];
			uint8_t codec[4];
			if (!ses->video.recvAll(name, 64, 10000) || !ses->video.recvAll(codec, 4, 10000)) {
				err = "no answer from the phone";
			} else if (be32(codec) != 0x68323634) { // "h264"
				err = "the phone cannot encode its screen";
			} else {
				name[63] = 0;
				{
					std::lock_guard<std::mutex> l(m_);
					phone_ = name;
				}
				if (s.audio)
					audio = std::thread([&] { audioLoop(ses->audio); });
				played = videoLoop(ses->video);
				if (played)
					lastLive_ = Clock::now(); // a still screen sends nothing: count from the drop-out
				else
					err = "the phone sent no picture";
			}
		}
		ses->video.abort();
		ses->audio.abort();
		// End the phone side for sure, so it puts "stay awake" and "show taps" back (its clean-up is a process of
		// its own). [] keeps pkill from finding its own shell.
		if (!ended) {
			adb::Socket k;
			char c[64];
			std::string pat = std::string("scid=[") + scid[0] + "]" + (scid + 1);
			if (client_.openService(k, d.serial, "shell:pkill -f '" + pat + "'", nullptr))
				while (k.recvAll(c, 1, 1500)) {
				}
		}
		ses->shell.abort();
		logger.join();
		if (audio.joinable())
			audio.join();
		if (!played && !lastError.empty())
			err = lastError;
		return played;
	}

	bool videoLoop(adb::Socket &v)
	{
		auto dec = std::make_unique<Decoder>();
		std::vector<uint8_t> config, data;
		uint8_t h[12];
		bool played = false;
		while (v.recvAll(h, 12)) {
			uint64_t flags = be64(h);
			if (flags >> 63) { // the phone's encoder starts anew (phone turned): so does ours, colours included
				dec = std::make_unique<Decoder>();
				config.clear();
				continue;
			}
			uint32_t n = be32(h + 8);
			if (n == 0 || n > 64u << 20)
				break;
			bool isConfig = flags >> 62 & 1;
			size_t at = isConfig ? 0 : config.size();
			data.resize(at + n);
			if (at)
				memcpy(data.data(), config.data(), at);
			if (!v.recvAll(data.data() + at, n))
				break;
			if (isConfig) {
				config.swap(data);
				continue;
			}
			config.clear();
			dec->feed(data, [&](const AVFrame *f) {
				showFrame(f);
				played = true;
			});
		}
		return played;
	}

	void audioLoop(adb::Socket &a)
	{
		uint8_t h[12];
		if (!a.recvAll(h, 4) || be32(h) != 0x00726177) { // "raw"; 0: the phone gives no sound (before Android 11)
			LOG(LOG_WARNING, "no sound from this phone");
			return;
		}
		std::vector<uint8_t> pcm;
		int64_t offset = 0;
		bool first = true;
		while (a.recvAll(h, 12)) {
			uint64_t pts = be64(h) & ((1ull << 61) - 1);
			uint32_t n = be32(h + 8);
			if (n == 0 || n > 8u << 20)
				break;
			pcm.resize(n);
			if (!a.recvAll(pcm.data(), n))
				break;
			int64_t now = (int64_t)os_gettime_ns(), t = (int64_t)pts * 1000;
			if (first || llabs(now - (t + offset)) > 200000000) { // follow the phone's clock, re-anchor after a jump
				offset = now - t;
				first = false;
			}
			struct obs_source_audio o = {};
			o.data[0] = pcm.data();
			o.frames = n / 4;
			o.speakers = SPEAKERS_STEREO;
			o.format = AUDIO_FORMAT_16BIT;
			o.samples_per_sec = 48000;
			o.timestamp = (uint64_t)(t + offset);
			obs_source_output_audio(source_, &o);
		}
	}

	obs_source_t *source_;
	adb::Client client_{adbPath(), adbPort()};
	std::mt19937 rng_{std::random_device{}()};
	std::atomic<bool> quit_{false}, visible_{false};

	// worker thread only
	Clock::time_point lastLive_{};
	bool hadPicture_ = false;

	std::mutex m_; // all below
	std::condition_variable cv_;
	Settings set_;
	State state_ = State::Connecting;
	std::string error_, phone_;
	std::shared_ptr<Session> session_;
	bool dropped_ = false, poke_ = false;
	int cardShown_ = -1;
	uint32_t width_, height_;
	std::thread thread_;
};

// ---------------------------------------------------------------------------------------------------------------

void fillPhones(obs_property_t *p)
{
	obs_property_list_clear(p);
	obs_property_list_add_string(p, obs_module_text("Phone.Auto"), "");
	std::vector<adb::Device> list;
	adb::Client c(adbPath(), adbPort());
	c.devices(list);
	for (const auto &d : list) {
		if (d.emulator())
			continue;
		obs_property_list_add_string(p, d.label().c_str(), d.serial.c_str());
	}
}

obs_properties_t *properties(void *data)
{
	Mirror *m = (Mirror *)data;
	obs_properties_t *p = obs_properties_create();
	if (m)
		obs_properties_add_text(p, "status", m->status().c_str(), OBS_TEXT_INFO);

	obs_property_t *l = obs_properties_add_list(p, "phone", obs_module_text("Phone"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	fillPhones(l);
	obs_property_set_modified_callback(l, [](obs_properties_t *, obs_property_t *pr, obs_data_t *s) {
		// keep a chosen phone in the list while it is unplugged
		std::string want = obs_data_get_string(s, "phone");
		for (size_t i = 0; i < obs_property_list_item_count(pr); i++)
			if (want == obs_property_list_item_string(pr, i))
				return false;
		obs_property_list_add_string(pr, (want + " - " + obs_module_text("Phone.Gone")).c_str(), want.c_str());
		return true;
	});
	obs_properties_add_button(p, "refresh", obs_module_text("Refresh"), [](obs_properties_t *, obs_property_t *, void *d) {
		if (d)
			((Mirror *)d)->refreshDialog(); // rebuilds status and list
		return false;
	});

	l = obs_properties_add_list(p, "max_size", obs_module_text("Size"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(l, obs_module_text("Size.Full"), 0);
	for (int v : {1920, 1440, 1080})
		obs_property_list_add_int(l, (std::to_string(v) + " px").c_str(), v);
	l = obs_properties_add_list(p, "fps", obs_module_text("Fps"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	for (int v : {30, 60})
		obs_property_list_add_int(l, std::to_string(v).c_str(), v);
	l = obs_properties_add_int_slider(p, "mbit", obs_module_text("Quality"), 2, 40, 1);
	obs_property_int_set_suffix(l, " Mbit/s");

	obs_properties_add_bool(p, "awake", obs_module_text("Awake"));
	obs_properties_add_bool(p, "touches", obs_module_text("Touches"));
	l = obs_properties_add_bool(p, "audio", obs_module_text("Audio"));
	obs_property_set_long_description(l, obs_module_text("Audio.Tip"));
	l = obs_properties_add_bool(p, "hints", obs_module_text("Hints"));
	obs_property_set_long_description(l, obs_module_text("Hints.Tip"));
	l = obs_properties_add_bool(p, "only_visible", obs_module_text("OnlyVisible"));
	obs_property_set_long_description(l, obs_module_text("OnlyVisible.Tip"));

	l = obs_properties_add_button(p, "kofi", "Ko-fi", [](obs_properties_t *, obs_property_t *, void *) { return false; });
	obs_property_button_set_type(l, OBS_BUTTON_URL);
	obs_property_button_set_url(l, (char *)"https://ko-fi.com/swtdr34mz");
	obs_properties_add_text(p, "about", "M1RR0R " M1RR0R_VERSION, OBS_TEXT_INFO);
	return p;
}

} // namespace

bool obs_module_load(void)
{
	adb::init();
	av_log_set_level(AV_LOG_QUIET);
	static struct obs_source_info i = {};
	i.id = "m1rr0r_phone";
	i.type = OBS_SOURCE_TYPE_INPUT;
	i.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	i.icon_type = OBS_ICON_TYPE_CAMERA;
	i.get_name = [](void *) { return obs_module_text("Source"); };
	i.create = [](obs_data_t *s, obs_source_t *src) -> void * { return new Mirror(s, src); };
	i.destroy = [](void *d) { delete (Mirror *)d; };
	i.update = [](void *d, obs_data_t *s) { ((Mirror *)d)->update(s); };
	i.save = [](void *d, obs_data_t *s) { ((Mirror *)d)->save(s); };
	i.show = [](void *d) { ((Mirror *)d)->visible(true); };
	i.hide = [](void *d) { ((Mirror *)d)->visible(false); };
	i.get_properties = properties;
	i.get_defaults = [](obs_data_t *s) {
		obs_data_set_default_string(s, "phone", "");
		obs_data_set_default_int(s, "max_size", 0);
		obs_data_set_default_int(s, "fps", 60);
		obs_data_set_default_int(s, "mbit", 16);
		obs_data_set_default_bool(s, "audio", false);
		obs_data_set_default_bool(s, "touches", false);
		obs_data_set_default_bool(s, "awake", true);
		obs_data_set_default_bool(s, "hints", true);
		obs_data_set_default_bool(s, "only_visible", false);
	};
	obs_register_source(&i);
	LOG(LOG_INFO, "version " M1RR0R_VERSION " loaded (scrcpy server " SCRCPY_VERSION ")");
	return true;
}
