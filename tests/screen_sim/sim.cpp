// Runs the touch screen code on a computer and checks that every page can be read to its end.
// The screen code is included as source, so that the checks can open each page directly.
#include "../../firmware/wlc_admin_console/wlc_ui.cpp"

uint32_t g_sim_ms = 1000;

namespace {
bool g_down = false;
int g_fx = 0, g_fy = 0;
uint16_t g_frame[480 * 320];
}  // namespace

namespace wlc {
uint64_t monotonic_ms() { return g_sim_ms; }
std::string base64_encode(const uint8_t*, size_t, bool) { return ""; }
void usb_cdc_log(const char*) {}
namespace board {
struct SimBoard : Driver {
  bool begin() override { return true; }
  Screen screen() const override { return {SIM_W, SIM_H, 1}; }
  void draw(int x, int y, int w, int h, uint16_t* p) override {
    for (int r = 0; r < h; r++) std::memcpy(g_frame + (y + r) * SIM_W + x, p + r * w, w * 2);
  }
  void backlight(uint8_t) override {}
  bool touch(int32_t& x, int32_t& y) override { x = g_fx; y = g_fy; return g_down; }
  bool touch_present() const override { return true; }
  bool touch_is_calibrated() const override { return SIM_W == 480; }
  bool set_upside_down(bool) override { return SIM_W == 480; }
  bool has_sound() const override { return true; }
  bool battery(Battery& b) override { b.present = b.external_power = b.charging = true; b.percent = 94; b.millivolts = 4100; return true; }
};
SimBoard g_sim_board;
Driver* driver() { return &g_sim_board; }
}  // namespace board
}  // namespace wlc

namespace {
int g_failed = 0;
std::string g_out;

void run(uint32_t ms, uint32_t step = 20) {
  for (uint32_t t = 0; t < ms; t += step) { g_sim_ms += step; wlc::ui::poll(); }
}
void shot(const std::string& name) {
  lv_refr_now(g_disp);
  if (FILE* f = fopen((g_out + "/" + name + ".ppm").c_str(), "wb")) {
    fprintf(f, "P6\n%d %d\n255\n", SIM_W, SIM_H);
    for (int i = 0; i < SIM_W * SIM_H; i++) {
      const uint16_t v = g_frame[i];
      const uint8_t c[3] = {uint8_t((v >> 11) * 255 / 31), uint8_t(((v >> 5) & 63) * 255 / 63), uint8_t((v & 31) * 255 / 31)};
      fwrite(c, 1, 3, f);
    }
    fclose(f);
  }
}
// A finger that moves up by `dy` in `ms`. `lift`: the touch chip misses single readings.
void drag_up(int x, int y, int dy, uint32_t ms, bool drops = false) {
  g_down = true; g_fx = x; g_fy = y;
  int n = 0;
  for (uint32_t t = 0; t < ms; t += 20, n++) {
    g_fy = y - (int)((int64_t)dy * t / ms);
    g_down = !(drops && n % 7 == 6);
    run(20);
  }
  g_down = false;
  run(900);
}
void check(bool ok, const std::string& what) {
  if (!ok) g_failed++;
  printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}
void wake() { g_last_activity_ms = millis(); run(60); }

// Opens a page and reads it to its end with one kind of finger.
void read_page(const std::string& name, const std::function<lv_obj_t*()>& open) {
  struct Finger { const char* what; int dy; uint32_t ms; bool drops; };
  const Finger fingers[] = {{"quick", 120, 200, false}, {"slow", 150, 4000, false}, {"with missed readings", 150, 1200, true}};
  for (const Finger& f : fingers) {
    wake();
    lv_obj_t* page = open();
    run(300);
    lv_obj_update_layout(page);
    const int hidden = lv_obj_get_scroll_bottom(page);
    if (f.ms == 200) {
      shot(name);
      printf("     %s: %d pixels below the edge\n", name.c_str(), std::max(0, hidden));
    }
    if (hidden <= 0) return;
    // The text follows the finger: one stroke must bring about as much as the finger moved.
    wake();
    drag_up(SIM_W * 2 / 3, SIM_H * 3 / 4, f.dy, f.ms, f.drops);
    const int moved = hidden - lv_obj_get_scroll_bottom(page);
    check(moved >= std::min(hidden, f.dy) * 7 / 10, name + ", one stroke with a " + f.what + " finger: " + std::to_string(moved) +
                                                        " of " + std::to_string(std::min(hidden, f.dy)) + " pixels");
    for (int i = 0; i < 12 && lv_obj_get_scroll_bottom(page) > 0; i++) {
      wake();
      drag_up(SIM_W * 2 / 3, SIM_H * 3 / 4, f.dy, f.ms, f.drops);
    }
    check(lv_obj_get_scroll_bottom(page) <= 0, name + ", " + f.what + " finger reaches the end");
    if (f.ms == 200) shot(name + "-end");
  }
}
}  // namespace

int main(int argc, char** argv) {
  g_out = argc > 1 ? argv[1] : ".";
  wlc::ui::Actions a;
  a.stage = [](const std::string&, bool, std::string&) { return true; };
  a.check_live_pin = [](const std::string&) { return false; };
  wlc::ui::begin(a);
  g_cal.valid = true;
  wlc::ui::Snapshot s;
  // The longest texts a board can have.
  s.serial = "deadbeef0001"; s.hostname = "a-very-long-name-of-32-characters"; s.fw_version = "2027.12.12+1234567";
  s.security_tier = "gobag_rescue"; s.usb_role = "device_hid_kvm"; s.deployment_mode = "lan_oob"; s.usb_ip = "198.18.42.1";
  s.ap_ssid = s.sta_ssid = "A Wi-Fi name with 32 characters!"; s.hotspot_ready = s.wifi_ready = true; s.active_ip = "198.51.100.200";
  s.ble_long_range = true; s.live_view = "pin"; s.ssh_fingerprint = "SHA256:abcdefghijklmnopqrstuvwxyz0123456789ABCDEFG";
  for (const char* p : {"/dev/ttyS1", "/dev/ttyS2", "/dev/ttyUSB0"}) {
    wlc::ui::PortRow r; r.path = p; r.baud = 921600; r.suggested_baud = 9600; r.online = true; r.rx_bytes = r.tx_bytes = 1234567890; s.ports.push_back(r);
  }
  auto sub = [](void (*open)(lv_event_t*)) { return [open]() { open(nullptr); return g_sub_body; }; };
  auto tab = [](uint32_t i) { return [i]() { close_sub(); lv_tabview_set_active(g_tabs, i, LV_ANIM_OFF); lv_obj_t* t = lv_obj_get_child(lv_tabview_get_content(g_tabs), i); lv_obj_scroll_to_y(t, 0, LV_ANIM_OFF); return t; }; };
  for (int ready = 0; ready < 2; ready++) {
    s.provisioned = ready;
    g_bat.percent = 4;  // adds a line to the confirm page
    s.pending_confirm = s.pending_mine = ready;
    s.confirm_remaining_sec = 88;
    wlc::ui::update(s);
    run(200);
    const std::string n = ready ? "ready-" : "new-";
    read_page(n + "home", tab(0));
    read_page(n + "ports", tab(1));
    read_page(n + "conn", tab(2));
    read_page(n + "more", tab(3));
    read_page(n + "setup", sub(open_setup_page));
  }
  read_page("display", sub(open_display_page));
  check(g_bright_level == 2 && g_volume == 2 && g_off_after_ms == 120000 && !g_upside_down, "scrolling changed no setting");
  read_page("usb", sub(open_usb_page));
  read_page("mode", sub(open_mode_page));
  read_page("ble", sub(open_ble_page));
  read_page("led", sub(open_led_page));
  read_page("info", sub(open_info_page));
  read_page("port", []() { open_port_editor(0); return g_sub_body; });
  {
    uint32_t baud; uint8_t bits; char parity; uint8_t stop;
    pe_read(baud, bits, parity, stop);
    check(baud == 921600 && bits == 8 && parity == 'N' && stop == 1, "scrolling changed nothing of the port");
  }
  {  // and a real tap still chooses: the middle of the last data bits button
    wake();
    open_port_editor(0);
    lv_obj_scroll_to_view(g_pe.bits, LV_ANIM_OFF);
    run(300);
    lv_area_t b;
    lv_obj_get_coords(g_pe.bits, &b);
    g_fx = b.x2 - 20; g_fy = (b.y1 + b.y2) / 2; g_down = true; run(100); g_down = false; run(200);
    check(segment_selected(g_pe.bits) == 3, "a tap still chooses");
  }
  read_page("pin", []() { open_pin_page("/dev/ttyS1"); return g_sub_body; });
  // Pages that cover everything: nothing on them may lie outside the screen.
  wake();
  close_sub();
  pick_usb("otg_host_vcp", "console cables");
  run(300); shot("boot-confirm");
  lv_obj_update_layout(g_boot_overlay);
  check(lv_obj_get_scroll_bottom(g_boot_overlay) <= 0 && lv_obj_get_scroll_top(g_boot_overlay) <= 0, "confirm page fits");
  boot_cancel();
  // Tapping "More" alone must also lead to the end.
  open_port_editor(0);
  run(300);
  for (int i = 0; i < 8 && lv_obj_get_scroll_bottom(g_sub_body) > 4; i++) {
    g_fx = SIM_W / 2; g_fy = SIM_H - 14; g_down = true; run(80); g_down = false; run(900);
  }
  check(lv_obj_get_scroll_bottom(g_sub_body) <= 4 && lv_obj_has_flag(g_more_bar, LV_OBJ_FLAG_HIDDEN), "tapping More reaches the end");
  // A change waits for "keep": the strip that says so must not cover the way back.
  open_info_page(nullptr);
  s.pending_confirm = true;
  wlc::ui::update(s);
  run(300);
  shot("pending");
  lv_area_t strip, head;
  lv_obj_get_coords(g_pend_strip, &strip);
  lv_obj_get_coords(g_sub, &head);
  check(!lv_obj_has_flag(g_pend_strip, LV_OBJ_FLAG_HIDDEN) && strip.y2 < head.y1, "the pending strip leaves Back free");
  // A name the board made itself, with either start, is shown as "Console 0001"; a person's name stays.
  const std::string six = s.serial.substr(s.serial.size() - 6), other = "ef0002";
  for (const std::string& n : {"wlc-console-" + six, "WC-console-" + six, std::string()}) {
    s.hostname = n;
    check(shown_name(s) == "Console 0001", "made name \"" + n + "\" is shown short");
  }
  for (const std::string& n : {std::string("WC-console-01"), "WC-console-" + other, std::string("rack-7")}) {
    s.hostname = n;
    check(shown_name(s) == n, "given name \"" + n + "\" is shown as it is");
  }
  open_setup_page(nullptr);
  on_setup_link(nullptr); run(300); shot("qr-setup"); close_qr();
  on_pairing_qr(nullptr); run(300); shot("qr-pairing"); close_qr();
  printf("%d failed\n", g_failed);
  return g_failed ? 1 : 0;
}
