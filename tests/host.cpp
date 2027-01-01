// A tiny OBS without windows: loads the plugin into the real libobs and does what stdin says.
#include <obs.h>
#include <obs-module.h>
#include <util/platform.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
static std::atomic<float> peak{0};
static std::atomic<int> audioCalls{0};
int main(int argc, char **argv)
{
	// host <gl|d3d11 module> <plugin> <data dir> <locale>
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc < 5)
		return 2;
	if (!obs_startup(argv[4], nullptr, nullptr))
		return 3;
	struct obs_video_info v = {};
	v.graphics_module = argv[1];
	v.fps_num = 60;
	v.fps_den = 1;
	v.base_width = v.output_width = 1920;
	v.base_height = v.output_height = 1080;
	v.output_format = VIDEO_FORMAT_NV12;
	v.colorspace = VIDEO_CS_709;
	v.range = VIDEO_RANGE_PARTIAL;
	v.scale_type = OBS_SCALE_BICUBIC;
	int r = obs_reset_video(&v);
	printf("video %d\n", r);
	struct obs_audio_info a = {48000, SPEAKERS_STEREO};
	obs_reset_audio(&a);
	obs_module_t *m = nullptr;
	r = obs_open_module(&m, argv[2], argv[3]);
	printf("module %d init %d\n", r, r == 0 && obs_init_module(m));
	obs_post_load_modules();
	obs_source_t *s = obs_source_create("m1rr0r_phone", "phone", nullptr, nullptr);
	printf("source %s\n", s ? obs_source_get_display_name("m1rr0r_phone") : "none");
	obs_set_output_source(0, s);
	obs_source_add_audio_capture_callback(
		s,
		[](void *, obs_source_t *, const struct audio_data *d, bool) {
			audioCalls++;
			for (uint32_t i = 0; i < d->frames; i++)
				peak = std::max(peak.load(), std::fabs(((float *)d->data[0])[i]));
		},
		nullptr);
	std::string line;
	while (std::getline(std::cin, line)) {
		std::istringstream in(line);
		std::string c, k, val;
		in >> c >> k >> val;
		if (c == "quit")
			break;
		if (c == "set") {
			obs_data_t *d = obs_source_get_settings(s);
			if (k == "phone")
				obs_data_set_string(d, k.c_str(), val.c_str());
			else if (val == "true" || val == "false")
				obs_data_set_bool(d, k.c_str(), val == "true");
			else
				obs_data_set_int(d, k.c_str(), atoi(val.c_str()));
			obs_source_update(s, nullptr);
			obs_data_release(d);
			printf("ok\n");
		} else if (c == "status") {
			obs_properties_t *p = obs_source_properties(s);
			printf("status %s |", obs_property_description(obs_properties_get(p, "status")));
			obs_property_t *l = obs_properties_get(p, "phone");
			for (size_t i = 0; i < obs_property_list_item_count(l); i++)
				printf(" %s;", obs_property_list_item_name(l, i));
			printf("\n");
			obs_properties_destroy(p);
		} else if (c == "audio") {
			printf("audio active=%d calls=%d peak=%.2f\n", obs_source_audio_active(s), audioCalls.exchange(0), peak.exchange(0));
		} else if (c == "shot") { // render the source as a scene would; the colours left and right, or the whole picture
			uint32_t w = obs_source_get_width(s), h = obs_source_get_height(s);
			if (!w || !h) {
				printf("shot 0x0\n");
				continue;
			}
			obs_enter_graphics();
			gs_texrender_t *t = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
			gs_stagesurf_t *st = gs_stagesurface_create(w, h, GS_RGBA);
			gs_texrender_begin(t, w, h);
			struct vec4 z;
			vec4_zero(&z);
			gs_clear(GS_CLEAR_COLOR, &z, 0, 0);
			gs_ortho(0, (float)w, 0, (float)h, -100, 100);
			obs_source_video_render(s);
			gs_texrender_end(t);
			gs_stage_texture(st, gs_texrender_get_texture(t));
			uint8_t *px;
			uint32_t ls;
			if (gs_stagesurface_map(st, &px, &ls)) {
				uint8_t *l = px + ls * (h / 2) + w / 4 * 4, *q = px + ls * (h / 2) + w * 3 / 4 * 4;
				printf("shot %ux%u %d,%d,%d %d,%d,%d\n", w, h, l[0], l[1], l[2], q[0], q[1], q[2]);
				if (!k.empty()) {
					FILE *f = fopen(k.c_str(), "wb");
					fprintf(f, "P6\n%u %u\n255\n", w, h);
					for (uint32_t y = 0; y < h; y++)
						for (uint32_t x = 0; x < w; x++)
							fwrite(px + ls * y + x * 4, 1, 3, f);
					fclose(f);
				}
				gs_stagesurface_unmap(st);
			}
			gs_stagesurface_destroy(st);
			gs_texrender_destroy(t);
			obs_leave_graphics();
		}
	}
	uint64_t t = os_gettime_ns();
	obs_set_output_source(0, nullptr);
	obs_source_release(s);
	obs_wait_for_destroy_queue();
	printf("closed in %d ms\n", (int)((os_gettime_ns() - t) / 1000000));
	obs_shutdown();
	printf("leaks %ld\n", bnum_allocs());
	return 0;
}
