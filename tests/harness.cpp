// Headless OBS: loads the plugin, shows a Live2D source, saves frames as PPM.
#include <obs.h>
#include <obs-module.h>
#include <util/platform.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include <chrono>
#include <functional>

static std::atomic<int> frameNo{0};
static std::vector<std::pair<int,std::string>> wantFrames; // frame index -> path
static uint32_t W, H;
static void raw_cb(void *, struct video_data *f) {
  int n = frameNo++;
  for (auto &w : wantFrames) if (w.first == n) {
    FILE *fp = fopen(w.second.c_str(), "wb"); fprintf(fp, "P7\nWIDTH %u\nHEIGHT %u\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", W, H);
    for (uint32_t y = 0; y < H; y++) fwrite(f->data[0] + y * f->linesize[0], 1, W * 4, fp);
    fclose(fp);
  }
}
int main(int argc, char **argv) {
  // usage: harness plugin.so datadir settings.json out_prefix canvasW canvasH frames [audio_file] [frame,frame...]
  if (argc < 8) { fprintf(stderr, "args\n"); return 1; }
  const char *plugin = argv[1], *datadir = argv[2], *settingsPath = argv[3], *prefix = argv[4];
  W = atoi(argv[5]); H = atoi(argv[6]); int frames = atoi(argv[7]);
  const char *audio = argc > 8 && *argv[8] ? argv[8] : nullptr;
  std::string list = argc > 9 ? argv[9] : "";
  if (list.empty()) wantFrames.push_back({frames - 1, std::string(prefix) + ".pam"});
  else { size_t p = 0; while (p < list.size()) { size_t c = list.find(',', p); if (c == std::string::npos) c = list.size();
      int f = atoi(list.substr(p, c - p).c_str()); wantFrames.push_back({f, std::string(prefix) + "_" + std::to_string(f) + ".pam"}); p = c + 1; } }

  const char *cfg = getenv("L2D_CONFIG_DIR");
  if (!obs_startup("en-US", cfg ? cfg : nullptr, nullptr)) { fprintf(stderr, "startup failed\n"); return 1; }
  struct obs_video_info ovi = {};
  ovi.adapter = 0; ovi.graphics_module = "libobs-opengl"; ovi.fps_num = 30; ovi.fps_den = 1;
  ovi.base_width = W; ovi.base_height = H; ovi.output_width = W; ovi.output_height = H;
  ovi.output_format = VIDEO_FORMAT_RGBA; ovi.colorspace = VIDEO_CS_SRGB; ovi.range = VIDEO_RANGE_FULL; ovi.gpu_conversion = true; ovi.scale_type = OBS_SCALE_BICUBIC;
  int rv = obs_reset_video(&ovi); if (rv != OBS_VIDEO_SUCCESS) { fprintf(stderr, "reset_video %d\n", rv); return 1; }
  struct obs_audio_info oai = {48000, SPEAKERS_STEREO}; obs_reset_audio(&oai);
  obs_add_module_path("/usr/lib/x86_64-linux-gnu/obs-plugins", "/usr/share/obs/obs-plugins/%module%");
  { obs_module_t *tf = nullptr; if (obs_open_module(&tf, "/usr/lib/x86_64-linux-gnu/obs-plugins/text-freetype2.so", "/usr/share/obs/obs-plugins/text-freetype2") == MODULE_SUCCESS) obs_init_module(tf); }
  if (audio) { obs_module_t *ff = nullptr; if (obs_open_module(&ff, "/usr/lib/x86_64-linux-gnu/obs-plugins/obs-ffmpeg.so", "/usr/share/obs/obs-plugins/obs-ffmpeg") == MODULE_SUCCESS) obs_init_module(ff); }
  obs_module_t *mod = nullptr;
  if (obs_open_module(&mod, plugin, datadir) != MODULE_SUCCESS || !obs_init_module(mod)) { fprintf(stderr, "module load failed\n"); return 1; }
  obs_post_load_modules();

  obs_data_t *settings = obs_data_create_from_json_file(settingsPath);
  obs_source_t *mic = nullptr;
  if (audio) {
    obs_data_t *ms = obs_data_create(); obs_data_set_string(ms, "local_file", audio); obs_data_set_bool(ms, "looping", true);
    mic = obs_source_create("ffmpeg_source", "TestMic", ms, nullptr); obs_data_release(ms);
    obs_set_output_source(1, mic);
    obs_data_set_string(settings, "audio_source", "TestMic");
  }
  obs_source_t *src = obs_source_create("l2dtuber_source", "Model", settings, nullptr);
  obs_data_release(settings);
  if (!src) { fprintf(stderr, "source create failed\n"); return 1; }

  // scene: source fit into canvas
  obs_scene_t *scene = obs_scene_create("scene");
  obs_source_t *bg = nullptr;
  if (getenv("BG_COLOR")) { // solid colour behind the model, composited by OBS itself
    obs_module_t *im = nullptr;
    if (obs_open_module(&im, "/usr/lib/x86_64-linux-gnu/obs-plugins/image-source.so", "/usr/share/obs/obs-plugins/image-source") == MODULE_SUCCESS) obs_init_module(im);
    obs_data_t *bs = obs_data_create(); obs_data_set_int(bs, "color", strtoll(getenv("BG_COLOR"), nullptr, 16));
    obs_data_set_int(bs, "width", W); obs_data_set_int(bs, "height", H);
    bg = obs_source_create("color_source_v3", "bg", bs, nullptr); obs_data_release(bs);
    obs_scene_add(scene, bg);
  }
  obs_sceneitem_t *item = obs_scene_add(scene, src);
  obs_set_output_source(0, obs_scene_get_source(scene));
  // wait until the model has a size, then fit
  for (int i = 0; i < 100 && obs_source_get_width(src) == 0; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  fprintf(stderr, "source size %ux%u\n", obs_source_get_width(src), obs_source_get_height(src));
  struct obs_transform_info ti; obs_sceneitem_get_info(item, &ti);
  ti.bounds_type = OBS_BOUNDS_SCALE_INNER; ti.bounds.x = (float)W; ti.bounds.y = (float)H; ti.bounds_alignment = OBS_ALIGN_CENTER;
  obs_sceneitem_set_info(item, &ti);

  frameNo = 0;
  obs_add_raw_video_callback(nullptr, raw_cb, nullptr);
  int clickAt = getenv("CLICK_SNAPSHOT") ? atoi(getenv("CLICK_SNAPSHOT")) : -1; bool clicked = false;
  const char *btnName = getenv("CLICK_BUTTON"); int btnAt = getenv("CLICK_BUTTON_AT") ? atoi(getenv("CLICK_BUTTON_AT")) : -1; bool btnDone = false;
  while (frameNo < frames) {
    if (!clicked && clickAt >= 0 && frameNo >= clickAt) {
      obs_properties_t *props = obs_source_properties(src);
      obs_property_t *btn = obs_properties_get(props, "vts_snapshot_btn");
      fprintf(stderr, "clicking snapshot (frame %d) -> %d\n", (int)frameNo, btn ? (int)obs_property_button_clicked(btn, src) : -1);
      obs_properties_destroy(props); clicked = true;
    }
    if (btnName && !btnDone && btnAt >= 0 && frameNo >= btnAt) {
      obs_properties_t *props = obs_source_properties(src);
      obs_property_t *b = obs_properties_get(props, btnName);
      fprintf(stderr, "clicking %s (frame %d) -> %s\n", btnName, (int)frameNo, b ? (obs_property_button_clicked(b, src) ? "ok" : "no-op") : "NOT FOUND");
      obs_properties_destroy(props); btnDone = true;
    }
    static bool hid = false, shown = false;
    if (getenv("HIDE_AT") && !hid && frameNo >= atoi(getenv("HIDE_AT"))) { obs_sceneitem_set_visible(item, false); hid = true; fprintf(stderr, "== hidden at frame %d\n", (int)frameNo); }
    if (getenv("SHOW_AT") && !shown && frameNo >= atoi(getenv("SHOW_AT"))) { obs_sceneitem_set_visible(item, true); shown = true; fprintf(stderr, "== shown at frame %d\n", (int)frameNo); }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (getenv("DUMP_PROPS")) { obs_properties_t *props = obs_source_properties(src);
    std::function<void(obs_properties_t*, int)> walk = [&](obs_properties_t *pp, int d) {
      for (obs_property_t *p = obs_properties_first(pp); p; obs_property_next(&p)) {
        fprintf(stderr, "PROP %*s%s | %s\n", d*2, "", obs_property_name(p), obs_property_description(p) ? obs_property_description(p) : "");
        if (obs_property_get_type(p) == OBS_PROPERTY_GROUP) walk(obs_property_group_content(p), d+1); } };
    walk(props, 0); obs_properties_destroy(props); }
  if (getenv("DUMP_STATUS")) { obs_properties_t *props = obs_source_properties(src); obs_property_t *st = obs_properties_get(props, "vts_status");
    fprintf(stderr, "STATUS: %s\n", st ? obs_property_description(st) : "?"); obs_properties_destroy(props); }
  obs_remove_raw_video_callback(raw_cb, nullptr);

  obs_data_t *after = obs_source_get_settings(src);
  if (getenv("DUMP_SETTINGS")) fprintf(stdout, "%s\n", obs_data_get_json(after));
  obs_data_release(after);
  obs_set_output_source(0, nullptr); obs_set_output_source(1, nullptr);
  obs_scene_release(scene); obs_source_release(src); if (bg) obs_source_release(bg); if (mic) obs_source_release(mic);
  obs_shutdown();
  return 0;
}
