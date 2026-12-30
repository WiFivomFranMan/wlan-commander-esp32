// Runs the touch screen code on a computer and checks that every page can be read to its end.
// The screen code is included as source, so that the checks can open each page directly.
#include "../../firmware/wlc_admin_console/wlc_ui.cpp"

uint32_t g_sim_ms = 1000;

namespace {
bool g_down = false, g_side = false;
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
  bool side_button() override { return g_side; }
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
  int done = 0;  // how often the screen changed something of the board
  a.stage = [&](const std::string&, bool, std::string&) { done++; return true; };
  a.confirm = a.rollback = [&]() { done++; return true; };
  a.port_live = [&](const std::string&, uint32_t, uint8_t, char, uint8_t) { done++; return true; };
  a.reboot = [&]() { done++; };
  a.check_screen_pin = [](const std::string& pin) { return pin == "2580"; };
  wlc::ui::begin(a);
  shot("lock-start");
  check(screen_locked() && !lv_obj_has_flag(g_lock_page, LV_OBJ_FLAG_HIDDEN), "nothing is shown before the settings are known");
  g_cal.valid = true;
  wlc::ui::Snapshot s;
  // The longest texts a board can have.
  s.serial = "deadbeef0001"; s.hostname = "a-very-long-name-of-32-characters"; s.fw_version = "2027.12.12+1234567";
  s.security_tier = "gobag_rescue"; s.usb_role = "device_hid_kvm"; s.deployment_mode = "lan_oob"; s.usb_ip = "198.18.42.1";
  s.ap_ssid = s.sta_ssid = "A Wi-Fi name with 32 characters!"; s.hotspot_ready = s.wifi_ready = true; s.active_ip = "198.51.100.200";
  s.web_certificate = std::string(64, '8'); s.ble_long_range = true; s.screen_lock = "none"; s.ssh_fingerprint = "SHA256:abcdefghijklmnopqrstuvwxyz0123456789ABCDEFG";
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
  {  // ----- The screen lock -----
    auto hidden = [](lv_obj_t* o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); };
    auto tap = [](int x, int y) { g_fx = x; g_fy = y; g_down = true; run(80); g_down = false; run(100); };
    auto tap_obj = [&](lv_obj_t* o) { lv_area_t r; lv_obj_update_layout(o); lv_obj_get_coords(o, &r); tap((r.x1 + r.x2) / 2, (r.y1 + r.y2) / 2); };
    lv_obj_t* pad = lv_obj_get_child(g_lock_pad, 1);
    auto key = [&](char k) {  // a finger on one key: 3 columns, 4 rows
      const std::string keys = "123456789<0>";
      const int i = (int)keys.find(k);
      lv_area_t r; lv_obj_update_layout(g_lock_pad); lv_obj_get_coords(pad, &r);
      tap(r.x1 + (i % 3 * 2 + 1) * lv_area_get_width(&r) / 6, r.y1 + (i / 3 * 2 + 1) * lv_area_get_height(&r) / 8);
    };
    auto type = [&](const std::string& pin) { for (char c : pin) key(c); key('>'); run(100); };
    auto unlock = [&]() { wake(); if (!hidden(g_lock_front)) tap_obj(g_lock_btn); type("2580"); return !screen_locked() && hidden(g_lock_page); };
    auto tab_page = [](uint32_t i) { return lv_obj_get_child(lv_tabview_get_content(g_tabs), i); };
    auto top_page = [&]() {  // the highest one that is visible
      for (int i = (int)lv_obj_get_child_count(lv_layer_top()) - 1; i >= 0; i--) if (!hidden(lv_obj_get_child(lv_layer_top(), i))) return lv_obj_get_child(lv_layer_top(), i);
      return (lv_obj_t*)nullptr;
    };
    // Locked means: the lock page is on top of everything, and everything below it is closed.
    auto shut = [&]() {
      return screen_locked() && !hidden(g_lock_page) && hidden(g_sub) && hidden(g_qr_overlay) && hidden(g_boot_overlay) && hidden(g_hold_ask) &&
             !g_qr_open && !g_boot_waiting && !wlc::ui::live_is_open() && lv_obj_get_child_count(g_sub_body) == 0 &&
             top_page() == g_lock_page;
    };
    s.provisioned = true; s.pending_confirm = false; s.hostname = "a-very-long-name-of-32-characters";
    s.screen_lock = "pin"; s.screen_lock_stamp = 1;
    wlc::ui::update(s);
    run(100);
    check(shut(), "a PIN is set: the screen locks at once");
    shot("lock");
    auto fits = [&](lv_obj_t* part, const char* what) {
      lv_obj_update_layout(part);
      check(lv_obj_get_scroll_bottom(part) <= 0 && lv_obj_get_scroll_top(part) <= 0, std::string(what) + " fits");
    };
    fits(g_lock_front, "lock page");
    const std::string seen = std::string(lv_label_get_text(g_lock_name)) + lv_label_get_text(g_lock_state) + lv_label_get_text(g_lock_note);
    check(seen.find(s.ap_ssid) == std::string::npos && seen.find(s.active_ip) == std::string::npos && seen.find("SHA256") == std::string::npos &&
          seen.find("ttyS") == std::string::npos, "the lock page tells no network name, address, key or port name");
    s.pending_confirm = s.pending_mine = true;
    wlc::ui::update(s); run(100); shot("lock-pending"); fits(g_lock_front, "lock page with a waiting change");
    check(!screen_locked() || done == 0, "a waiting change stays as it is");
    s.pending_confirm = s.pending_mine = false;
    wlc::ui::update(s);
    tap_obj(g_lock_btn);
    check(hidden(g_lock_front) && !hidden(g_lock_pad), "Unlock asks for the PIN");
    shot("pin"); fits(g_lock_pad, "PIN page");
    key('2'); key('5'); run(60); shot("pin-typing");
    check(g_pin == "25", "keys type digits");
    key('<');
    check(g_pin == "2", "the delete key takes one away");
    key('>');
    check(g_pin == "2" && screen_locked(), "a short PIN is not tried");
    key('<');
    type("1111"); shot("pin-wrong");
    check(screen_locked() && std::string(lv_label_get_text(g_pin_text)).find("Wrong") == 0, "a wrong PIN stays locked");
    check(unlock(), "the right PIN opens");
    run(200); shot("home-unlocked");
    check(lv_tabview_get_tab_active(g_tabs) == kTabHome && lv_obj_get_scroll_top(tab_page(kTabHome)) == 0, "and shows Home from its top");

    // Every page and every window that can be open when the screen locks, then a finger everywhere.
    struct Open { const char* what; std::function<void()> open; };
    const std::vector<Open> all = {
        {"Home", [&]() { tab(0)(); }}, {"Ports", [&]() { tab(1)(); }}, {"Conn", [&]() { tab(2)(); }}, {"More", [&]() { tab(3)(); }},
        {"port settings", []() { open_port_editor(0); }},
        {"an open list of speeds", []() { open_port_editor(0); lv_dropdown_open(g_pe.baud); }},
        {"live view", []() { request_live("/dev/ttyS1"); }},
        {"display", []() { open_display_page(nullptr); }}, {"USB mode", []() { open_usb_page(nullptr); }},
        {"connection mode", []() { open_mode_page(nullptr); }}, {"Bluetooth", []() { open_ble_page(nullptr); }},
        {"status light", []() { open_led_page(nullptr); }}, {"device info", []() { open_info_page(nullptr); }},
        {"setup", []() { open_setup_page(nullptr); }}, {"pairing code", []() { on_pairing_qr(nullptr); }},
        {"SSH code", []() { on_ssh_qr(nullptr); }}, {"setup link code", []() { on_setup_link(nullptr); }},
        {"USB waiting for BOOT", []() { pick_usb("otg_host_vcp", "console cables"); }},
        {"restart waiting for BOOT", []() { on_reboot(nullptr); }},
        {"question about calibration", []() { g_hold_ask_requested = true; }},
        {"calibration asked for", []() { g_cal_requested = true; }},
        {"a waiting change", [&]() { s.pending_confirm = s.pending_mine = true; wlc::ui::update(s); }},
        {"a message", []() { toast("Saved"); }},
    };
    const uint32_t lists = lv_obj_get_child_count(lv_screen_active());
    for (const Open& o : all) {
      const std::string what = o.what;
      if (screen_locked() && !unlock()) { check(false, what + ": did not open before"); break; }
      wake();
      o.open();
      if (what != "calibration asked for") run(40);
      g_down = true; g_fx = SIM_W / 2; g_fy = SIM_H / 2;  // a finger is down while it locks
      if (what != "calibration asked for") run(40);
      const int before = done;
      lock_now(); sync_lock_page();
      g_down = false; run(100);
      s.pending_confirm = s.pending_mine = false;
      wlc::ui::update(s);
      const bool closed = shut() && lv_obj_get_child_count(lv_screen_active()) == lists;
      const int writes = Preferences::writes();
      const float cal = g_cal.a;
      for (int y = 6; y < SIM_H; y += 22) for (int x = 6; x < SIM_W; x += 22) {  // the front, and the PIN page behind Unlock
        if (!hidden(g_lock_pad) && y % 3 == 0) lock_show_front();
        tap(x, y);
      }
      for (int i = 0; i < 6; i++) { wake(); drag_up(SIM_W * (i % 3 + 1) / 4, SIM_H - 10, i < 3 ? SIM_H - 20 : -20, 200); }
      wake();
      const bool boot_free = !wlc::ui::consume_boot_press();
      run(60);
      lock_show_front();
      // Only the counter of wrong PINs may be written.
      const int tries = (Preferences::writes() - writes);
      check(closed && screen_locked() && hidden(g_sub) && !wlc::ui::live_is_open() && !g_qr_open && !g_boot_waiting && boot_free &&
            done == before && g_cal.a == cal && g_bright_level == 2 && g_volume == 2 && g_off_after_ms == 120000 && !g_upside_down &&
            tries <= 12, "locked over \"" + what + "\": closed, and no finger does anything");
      g_lock.finish_try(true, wlc::monotonic_ms()); g_lock.lock();  // forget the wrong tries of these taps
    }
    // The second barrier: even a page that asks all the same changes nothing.
    {
      const int before = done;
      std::string err;
      const bool any = g_actions.stage("{}", true, err) || g_actions.confirm() || g_actions.rollback() || g_actions.port_live("/dev/ttyS1", 9600, 8, 'N', 1);
      g_actions.reboot();
      on_pairing_qr(nullptr); on_undo(nullptr); on_keep(nullptr); request_live("/dev/ttyS1"); more_bar_tapped();
      check(!any && done == before && !g_qr_open && !wlc::ui::live_is_open() && err == "screen_locked", "locked: every action refuses by itself");
      run(3500);
    }
    // When it locks by itself.
    check(unlock(), "opens again");
    const int before = done;
    std::string err;
    check(g_actions.stage("{}", true, err) && done == before + 1, "unlocked: actions work");
    request_live("/dev/ttyS1"); run(100);
    check(wlc::ui::live_is_open() && screen_locked() == false, "unlocked: the live view opens without a second question");
    run(125000);
    check(g_screen == ScreenState::Off && shut(), "dark after two minutes, also over a live view on the charger: locked");
    g_down = true; g_fx = SIM_W / 2; g_fy = SIM_H - 30; run(100); g_down = false; run(100);
    check(g_screen == ScreenState::On && !hidden(g_lock_front) && screen_locked(), "the first touch only wakes it, and it is locked");
    check(unlock(), "opens again");
    g_side = true; run(100); g_side = false; run(100);
    check(g_screen == ScreenState::Off && shut(), "the side button: dark and locked");
    check(unlock(), "opens again");
    g_off_after_ms = 0;
    run(9 * 60 * 1000);
    const bool still = !screen_locked();
    run(2 * 60 * 1000);
    check(still && shut(), "never dark: locks ten minutes after the last touch");
    check(unlock(), "opens again");
    g_side = true; run(100); g_side = false; run(100);
    check(shut(), "never dark: the side button locks");
    g_off_after_ms = 120000;
    check(unlock(), "opens again");
    wake();
    tap_obj(g_bar_lock_btn);
    check(shut(), "the Lock button locks");
    check(unlock(), "opens again");
    tab(3)(); run(100);
    shot("more-unlocked");
    tap_obj(g_more_lock_row);
    check(shut(), "the row under More locks");
    // Changes from outside.
    check(unlock(), "opens again");
    request_live("/dev/ttyS1");
    s.screen_lock_stamp = 2; wlc::ui::update(s); run(60);
    check(shut(), "the owner changed the PIN: locked");
    wake(); tap_obj(g_lock_btn);
    g_sim_task.later = true; type("2580");
    s.screen_lock_stamp = 3; wlc::ui::update(s);
    g_sim_task.fn(g_sim_task.arg); run(100);
    check(screen_locked(), "the PIN changed while the old one was being checked: locked");
    wake(); type("2580");
    g_side = true; run(100); g_side = false; run(100);
    g_sim_task.fn(g_sim_task.arg); run(100);
    check(g_screen == ScreenState::Off && screen_locked(), "dark while the PIN was being checked: locked");
    g_sim_task.later = false;
    wake(); tap_obj(g_lock_btn); key('2'); key('5');
    g_side = true; run(100); g_side = false; run(100);
    check(g_pin.empty() && !hidden(g_lock_front), "dark forgets the digits typed so far");
    // Wrong PINs.
    wake(); tap_obj(g_lock_btn);
    for (int i = 0; i < 5; i++) { wake(); type("1111"); }
    s.confirm_remaining_sec = 0; wlc::ui::update(s); shot("pin-wait"); fits(g_lock_pad, "PIN page with a wait");
    check(lv_obj_get_height(g_pin_text) <= 44, "the text of the wait fits above the keys");
    check(std::string(lv_label_get_text(g_pin_text)).find("Wrong PIN.\nWait") == 0, "five wrong PINs: wait");
    wake(); type("2580");
    check(screen_locked(), "and the right one does not help before the wait is over");
    run(31000); wake(); type("2580");
    check(!screen_locked(), "after the wait it opens");
    // A calibration made at the locked screen is only kept when the PIN follows.
    lock_now(); run(60);
    g_cal.valid = true; cal_save(g_cal);
    g_cal.c = 5; g_cal_unkept = true;
    g_side = true; run(100); g_side = false; run(100);
    check(g_cal.c == 0 && !g_cal_unkept, "calibration at the locked screen: gone when it goes dark");
    wake(); g_cal.c = 1; g_cal_unkept = true;
    check(unlock(), "opens again");
    g_cal.c = 0; cal_load();
    check(g_cal.c == 1, "calibration at the locked screen: kept with the right PIN");
    g_cal.c = 0; cal_save(g_cal);
    if (!g_board->touch_is_calibrated()) {
      lock_now(); run(60); wake();
      g_fx = SIM_W / 2; g_fy = 20; g_down = true; run(8300); g_down = false; run(900);
      check(!hidden(g_hold_ask), "a badly calibrated screen: 8 seconds still ask, also locked");
      tap(SIM_W / 2, SIM_H / 2);  // nobody taps the crosses
      check(screen_locked() && !hidden(g_lock_page) && hidden(g_hold_ask), "and it stays locked");
    }
    // Set up, but nobody ever chose: locked, and it says how the owner gets in.
    s.screen_lock = ""; s.screen_lock_stamp = 4; wlc::ui::update(s); wake(); run(60);
    shot("lock-no-pin"); fits(g_lock_front, "lock page without a PIN");
    check(shut() && hidden(g_lock_btn) && std::string(lv_label_get_text(g_lock_note)).find("Ctrl-] and then v") != std::string::npos, "no PIN chosen: locked, with the way for the owner");
    // No lock, chosen on purpose; and a board that is not set up.
    s.screen_lock = "none"; s.screen_lock_stamp = 5; wlc::ui::update(s); run(60);
    check(!screen_locked() && hidden(g_lock_page) && hidden(g_bar_lock_btn), "no lock: open, without a Lock button");
    run(125000);
    check(g_screen == ScreenState::Off && !screen_locked(), "no lock: dark does not lock");
    s.screen_lock = ""; s.provisioned = false; wlc::ui::update(s); wake(); run(60);
    check(!screen_locked(), "not set up: open");
    s.provisioned = true; wlc::ui::update(s); run(60);
    check(shut(), "set up without a choice: locks");
    s.screen_lock = "none"; s.screen_lock_stamp = 6; wlc::ui::update(s); run(60);
  }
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
