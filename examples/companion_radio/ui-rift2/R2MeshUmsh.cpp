#include "R2App.h"

// MESH on a UMSHNO engine: the UMSH nodes this device knows, and which of them are
// contacts.
//
// UMSH has no hop hashes for a route map and no advert-path cache; what it has is
// a store of nodes, each named by its whole public key, heard from their
// advertisements and their messages, some of them saved as contacts. So this is
// MeshCore's MESH in shape - a list on the left, the node under the cursor on the
// right, ENTER for what can be done with it - drawn from UMSH's facts. Contacts
// come first, then nodes only heard; each most recently heard first.
//
// Every action here goes by the whole key. A name is only what a node says it is
// called, and the first bytes of a key are for reading, never for looking up.
//
// The MeshCore MESH (R2Mesh.cpp) is not built into a UMSHNO image, nor this into
// a MeshCore one.

#ifdef RIFT_UMSH
#include "umsh/R2Umsh.h"

namespace r2 {

#define UMESH_MAX 96

// "4m", "2h" - or "never".
static void heardText(uint32_t ago_s, char* out, size_t n) {
  if (ago_s == 0xFFFFFFFFu) { snprintf(out, n, "never"); return; }
  if (ago_s > 49u * 86400u) { snprintf(out, n, "%ud", (unsigned) (ago_s / 86400u)); return; }
  ageText(ago_s * 1000u, out, n);
}

// The newest acknowledged message to this node: what shows the way there works.
static const RiftMsgLog::Entry* lastAck(const uint8_t* key) {
  RiftConvKey want = riftConvDM(key);
  RiftMsgLog& log = msgLog();
  for (int b = 0; b < log.count; b++) {
    const RiftMsgLog::Entry* e = log.peek(b);
    if (e == NULL) break;
    if (e->outgoing && e->delivered && riftConvSame(e->conv, want)) return e;
  }
  return NULL;
}

// Selected by the next refresh: a contact just added is where the cursor goes.
static uint8_t s_focus_key[32];
static bool s_focus = false;

// ---- what can be done with a node -------------------------------------------
enum { UA_MESSAGE = 1, UA_SAVE, UA_FORGET, UA_DETAILS };
static uint8_t s_ua_key[32];

static void nodeDetails() {
  UNode n;
  if (!unodeFind(s_ua_key, &n)) { shell().toast("This node is no longer known", 1400, TOAST_WARN); return; }
  static char L[8][56];
  const char* P[8];
  int k = 0;
  char nm[40], t[48];
  unodeLabel(n, t, sizeof(t));
  translate(nm, t, sizeof(nm));
  snprintf(L[k++], 56, "%s", nm);
  snprintf(L[k++], 56, "%s  " R2_S_BULLET "  %s", n.contact ? "Contact" : "Heard, not saved",
           n.verified ? "identity signed by its key" : "name not signed");
  // The address is the identity: whole, in the two halves a line holds.
  char addr[64];
  addressText(n.key, addr, sizeof(addr));
  size_t al = strlen(addr);
  snprintf(L[k++], 56, "Address %.*s", (int) (al > 24 ? 24 : al), addr);
  if (al > 24) snprintf(L[k++], 56, "        %s", addr + 24);
  heardText(n.heard_ago_s, t, sizeof(t));
  if (n.heard_ago_s == 0xFFFFFFFFu) snprintf(L[k++], 56, "Not heard by this device");
  else if (n.hops == 1) snprintf(L[k++], 56, "Heard %s ago, directly", t);
  else if (n.hops > 1) snprintf(L[k++], 56, "Heard %s ago, %d repeater%s between", t, n.hops - 1, n.hops == 2 ? "" : "s");
  else snprintf(L[k++], 56, "Heard %s ago", t);
  if (n.route == 0xFF) snprintf(L[k++], 56, "Route back: none learned - sends flood");
  else if (n.route == 0) snprintf(L[k++], 56, "Route back: direct");
  else snprintf(L[k++], 56, "Route back: %d repeater%s", n.route, n.route == 1 ? "" : "s");
  if (n.rssi_dbm != R2U_UNKNOWN_I16 && n.snr_cb != R2U_UNKNOWN_I16) {
    int snr = n.snr_cb;
    snprintf(L[k++], 56, "Signal %d dBm, SNR %s%d.%d dB%s", n.rssi_dbm, snr < 0 ? "-" : "",
             (snr < 0 ? -snr : snr) / 10, (snr < 0 ? -snr : snr) % 10, n.forwards ? ", repeats" : "");
  } else if (n.forwards) snprintf(L[k++], 56, "Repeats others' frames");
  for (int i = 0; i < k; i++) P[i] = L[i];
  shell().info("NODE", P, k);
}

static void onForget(void*, bool yes) {
  if (!yes) return;
  if (contactForget(s_ua_key)) {
    riftLogf("contact forgotten %02X%02X%02X%02X", s_ua_key[0], s_ua_key[1], s_ua_key[2], s_ua_key[3]);
    shell().toast("Forgotten - still listed as heard", 1600, TOAST_OK);
  } else shell().toast("Could not forget it", 1600, TOAST_WARN);
}

static void saveContact(const uint8_t* key) {
  int r = contactSave(key);
  static const char* WHY[] = { "Saved as a contact", "Not a node this device knows", "That is this device",
                               "Contacts are full", "The contact could not be saved" };
  riftLogf("contact save %02X%02X%02X%02X: %d", key[0], key[1], key[2], key[3], r);
  shell().toast(WHY[r >= 0 && r <= 4 ? r : 4], 1600, r == CONTACT_OK ? TOAST_OK : TOAST_WARN);
}

static void onUmshAction(void*, int id) {
  if (id == UA_MESSAGE) {
    Conv c;
    if (convForPeer(s_ua_key, &c)) openThread(c);
    else shell().toast("This node is no longer known", 1400, TOAST_WARN);
  } else if (id == UA_SAVE) {
    saveContact(s_ua_key);
  } else if (id == UA_FORGET) {
    UNode n;
    char t[40], nm[44];
    if (!unodeFind(s_ua_key, &n)) return;
    unodeLabel(n, t, sizeof(t));
    translate(nm, t, sizeof(nm));
    static char title[40];
    snprintf(title, sizeof(title), "FORGET %.26s", nm);
    static const char* L[] = { "It stays in MESH while it is heard, and", "your conversation with it stays too." };
    shell().confirm(title, L, 2, "KEEP", "FORGET", onForget, NULL, "It can be saved again at any time.");
  } else if (id == UA_DETAILS) {
    nodeDetails();
  }
}

void openNodeActions(const uint8_t* key) {
  UNode n;
  if (key == NULL || !unodeFind(key, &n)) { shell().toast("This node is no longer known", 1400, TOAST_WARN); return; }
  memcpy(s_ua_key, n.key, 32);
  static char title[28];
  char nm[40], t[36];
  unodeLabel(n, t, sizeof(t));
  translate(nm, t, sizeof(nm));
  snprintf(title, sizeof(title), "%.26s", nm);
  MenuItem it[4];
  int k = 0;
  it[k++] = { "Message", UA_MESSAGE, "", false };
  if (n.contact) it[k++] = { "Forget this contact", UA_FORGET, "", true };
  else it[k++] = { "Save as a contact", UA_SAVE, "", false };
  it[k++] = { "Details and address", UA_DETAILS, "", false };
  shell().menu(title, it, k, onUmshAction, NULL);
}

// ---- adding a contact by its address -----------------------------------------
static bool onAddContact(void*, const char* text) {
  uint8_t key[32];
  int r = contactAdd(text, key);
  riftLogf("contact add: %d", r);
  if (r == CONTACT_INVALID) { shell().toast("Not a UMSH address - check every character", 2000, TOAST_WARN); return false; }
  if (r == CONTACT_SELF) { shell().toast("That is this device's own address", 1800, TOAST_WARN); return false; }
  if (r == CONTACT_FULL) { shell().toast("Contacts are full - forget one first", 2000, TOAST_WARN); return true; }
  if (r != CONTACT_OK) { shell().toast("The contact could not be saved", 1800, TOAST_WARN); return true; }
  memcpy(s_focus_key, key, 32);
  s_focus = true;
  shell().toast("Saved as a contact", 1600, TOAST_OK);
  shell().go(SPACE_MESH);
  return true;
}

void flowAddContact() {
  shell().input("ADD CONTACT",
                "Their UMSH address, all 44 letters and digits,\n"
                "or their umsh:n: link. Case matters.\n"
                "A RIFT shows its own in MESH, from the menu.",
                "", R2_FIELD_MAX, false, onAddContact, NULL, false);
}

// UMSH has no "who is in range" round; an advertisement asks nothing of anyone.
void startDiscover() {
  shell().toast("UMSH has no discovery round - send an advert", 2000, TOAST_WARN);
}

// ---- the screen ------------------------------------------------------------------
class UmshMeshView : public View {
  UNode* _n;
  int _count = 0, _contacts = 0, _total = 0, _recent = 0;
  ListNav _nav;
  uint8_t _sel_key[32];
  bool _have_sel = false;
  Field _filter;
  uint32_t _refreshed = 0;
  bool _fresh = false;
  int _list_y = 0, _rows = 0;

  static const int HEAD_H = 18;
  static const int LIST_W = 180;

  void capture() {
    if (_nav.sel < 0 || _nav.sel >= _count) { _have_sel = false; return; }
    memcpy(_sel_key, _n[_nav.sel].key, 32);
    _have_sel = true;
  }

  void refresh() {
    int all = unodeCount();
    _total = 0; _contacts = 0; _recent = 0; _count = 0;
    // Contacts, then the rest: two passes over the engine's order, which is recency.
    for (int pass = 0; pass < 2; pass++) {
      for (int i = 0; i < all && _count < UMESH_MAX; i++) {
        UNode u;
        if (!unodeAt(i, &u) || u.contact != (pass == 0)) continue;
        if (pass == 0) _contacts++;
        _total++;
        if (u.heard_ago_s < 1800u) _recent++;
        char label[40];
        unodeLabel(u, label, sizeof(label));
        if (!riftNodeMatches(label, u.key, sizeof(u.key), _filter.buf)) continue;
        _n[_count++] = u;
      }
    }
    if (s_focus) { memcpy(_sel_key, s_focus_key, 32); _have_sel = true; s_focus = false; }
    // The cursor is an identity: it follows the node by its whole key, and adopts
    // what is there when that node is gone rather than moving on silently.
    if (_have_sel) {
      int at = -1;
      for (int i = 0; i < _count; i++) if (memcmp(_n[i].key, _sel_key, 32) == 0) { at = i; break; }
      if (at >= 0) _nav.sel = at; else _have_sel = false;
    }
    if (_nav.sel >= _count) _nav.sel = _count > 0 ? _count - 1 : 0;
    if (!_have_sel) capture();
    _refreshed = nowMs(); _fresh = true;
  }

  void drawHead(Gfx& g, const Rect& r) {
    char t[64];
    int y = r.y;
    if (!_filter.empty()) {
      g.icon(R2_IC_SEARCH, PAD, y + 1, theme.hi);
      drawFieldLine(g, R2_BD, PAD + 17, y, 130, _filter, theme.ink, true);
      snprintf(t, sizeof(t), "%d OF %d", _count, _total);
      g.textRight(R2_SM, SCREEN_W - PAD, y + 2, t, theme.ink3);
    } else {
      snprintf(t, sizeof(t), "%d CONTACT%s  " R2_S_BULLET "  %d HEARD  " R2_S_BULLET "  %d IN 30 MIN",
               _contacts, _contacts == 1 ? "" : "S", _total - _contacts, _recent);
      g.text(R2_SM, PAD, y + 2, t, theme.ink3);
      g.textRight(R2_SM, SCREEN_W - PAD, y + 2, "UMSH", theme.ink3);
    }
    g.hline(0, y + HEAD_H - 1, SCREEN_W, theme.line);
  }

  void drawRow(Gfx& g, int y, int i, bool sel) {
    const UNode& u = _n[i];
    if (sel) drawSelection(g, 0, y, LIST_W - 4, ROW_H);
    Color ink = sel ? theme.sel_ink : theme.ink;
    Color dim = sel ? theme.sel_ink : theme.ink2;
    // A contact is a person shape; a node only heard is a dot, filled inside half an
    // hour and hollow after - and nothing for one never heard here.
    if (u.contact) g.icon(R2_IC_PERSON, PAD - 1, y + 1, sel ? theme.sel_ink : theme.hi);
    else if (u.heard_ago_s != 0xFFFFFFFFu) g.text(R2_SM, PAD, y + 2, u.heard_ago_s < 1800u ? R2_S_DOT : R2_S_RING, ink);
    char label[40], nm[44];
    unodeLabel(u, label, sizeof(label));
    translate(nm, label, sizeof(nm));
    g.textFit(u.contact ? R2_BD : R2_MD, PAD + 14, y, LIST_W - 4 - (PAD + 14) - 60, nm, ink);
    char t[8];
    if (u.hops == 0) snprintf(t, sizeof(t), "?");
    else snprintf(t, sizeof(t), "%d", u.hops - 1);       // repeaters between, as MeshCore's MESH counts
    const int hx = LIST_W - 59;
    g.frame(hx, y + 2, 17, 12, u.hops == 0 ? dim : ink);
    g.textCentre(R2_SM, hx + 9, y + 2, t, u.hops == 0 ? dim : ink);
    heardText(u.heard_ago_s, t, sizeof(t));
    g.textRight(R2_SM, LIST_W - 13, y + 2, u.heard_ago_s == 0xFFFFFFFFu ? "-" : t, dim);
  }

  void drawDetail(Gfx& g, const Rect& r, int top) {
    const int x = LIST_W + 6, w = SCREEN_W - x - PAD;
    g.vline(LIST_W, top, r.bottom() - top, theme.line);
    if (_count == 0) return;
    const UNode& u = _n[_nav.sel];
    int y = top + 3;
    char label[40], nm[44], t[56], k[12];
    unodeLabel(u, label, sizeof(label));
    translate(nm, label, sizeof(nm));
    g.icon(R2_IC_PERSON, x, y + 2, u.contact ? theme.hi : theme.ink3);
    y += wrapDraw(g, R2_BD, x + 16, y, w - 16, nm, theme.ink, LINE_H, 0, 2) * LINE_H;
    shortKey(u.key, k, sizeof(k));
    snprintf(t, sizeof(t), "%s" R2_S_ELLIP "  %s", k, u.contact ? "contact" : "heard, not saved");
    g.textFit(R2_SM, x, y, w, t, u.contact ? theme.ok : theme.ink3);
    y += 15;
    g.textFit(R2_SM, x, y, w, u.verified ? "identity signed by its key" : "name not signed", u.verified ? theme.ink2 : theme.warn);
    y += 15;

    char age[16];
    heardText(u.heard_ago_s, age, sizeof(age));
    if (u.heard_ago_s == 0xFFFFFFFFu) snprintf(t, sizeof(t), "not heard here");
    else if (u.hops == 1) snprintf(t, sizeof(t), "%s ago, direct", age);
    else if (u.hops > 1) snprintf(t, sizeof(t), "%s ago, %d hops", age, u.hops - 1);
    else snprintf(t, sizeof(t), "heard %s ago", age);
    g.textFit(R2_MD, x, y, w, t, theme.ink2);
    y += LINE_H;
    if (u.rssi_dbm != R2U_UNKNOWN_I16 && u.snr_cb != R2U_UNKNOWN_I16) {
      int s = u.snr_cb;
      snprintf(t, sizeof(t), "%d dBm  SNR %s%d.%d", u.rssi_dbm, s < 0 ? "-" : "", (s < 0 ? -s : s) / 10, (s < 0 ? -s : s) % 10);
      g.textFit(R2_MD, x, y, w, t, theme.ink2);
      y += LINE_H;
    }
    if (u.route == 0xFF) snprintf(t, sizeof(t), "route: none yet, floods");
    else if (u.route == 0) snprintf(t, sizeof(t), "route: direct");
    else snprintf(t, sizeof(t), "route: %d repeater%s", u.route, u.route == 1 ? "" : "s");
    g.textFit(R2_MD, x, y, w, t, theme.ink2);
    y += LINE_H;
    const RiftMsgLog::Entry* ack = lastAck(u.key);
    if (ack != NULL) {
      if (ack->trip_ms == RIFT_TRIP_UNKNOWN) snprintf(t, sizeof(t), R2_S_CHECK " acknowledged");
      else snprintf(t, sizeof(t), R2_S_CHECK " reached in %u.%us", (unsigned) (ack->trip_ms / 1000u), (unsigned) ((ack->trip_ms % 1000u) / 100u));
      g.textFit(R2_MD, x, y, w, t, theme.ok);
    } else g.textFit(R2_MD, x, y, w, "no ack from it yet", theme.ink3);
    y += LINE_H + 4;
    g.hline(x, y, w, theme.line);
    y += 4;
    g.textFit(R2_SM, x, y, w, R2_S_ENTER " message, save, address", theme.ink3);
  }

  void open() { if (_count > 0) openNodeActions(_n[_nav.sel].key); }

 public:
  UmshMeshView() { _n = (UNode*) bigAlloc(sizeof(UNode) * UMESH_MAX); _filter.set("", 16); memset(_sel_key, 0, sizeof(_sel_key)); }

  const char* title() override { return "MESH"; }
  Field* field() override { return &_filter; }
  void onEnter() override { _fresh = false; }

  int render(Gfx& g, const Rect& r) override {
    if (!_fresh || nowMs() - _refreshed >= 2000 || s_focus) refresh();
    drawHead(g, r);
    int top = r.y + HEAD_H;
    _list_y = top + 2;
    _rows = (r.bottom() - _list_y) / ROW_H;
    if (_count == 0) {
      Rect e = { 0, (int16_t) top, SCREEN_W, (int16_t) (r.bottom() - top) };
      if (!_filter.empty()) drawEmpty(g, e, "Nothing matches", "BACKSPACE clears the search.");
      else drawEmpty(g, e, "No UMSH nodes known yet", "SPACE, then Advert. Others appear here when they advert.");
      return 1000;
    }
    _nav.window(_count, _rows);
    g.clip(0, _list_y, LIST_W, _rows * ROW_H);
    for (int i = _nav.top; i < _count && i < _nav.top + _rows; i++) drawRow(g, _list_y + (i - _nav.top) * ROW_H, i, i == _nav.sel);
    g.clip(r);
    g.thumb(LIST_W - 3, _list_y, _rows * ROW_H, _nav.top, _count, _rows);
    drawDetail(g, r, top);
    return 1000;
  }

  bool key(uint8_t k) override {
    if (!_fresh) refresh();
    if (k == K_UP || k == K_DOWN) { _nav.key(k, _count); capture(); return true; }
    if (k == K_ENTER) { open(); return true; }
    if (k == K_LEFT || k == K_RIGHT) return !_filter.empty();
    bool had = !_filter.empty();
    if (_filter.key(k, nowMs())) { _have_sel = false; _nav.reset(); refresh(); return true; }
    if (k == K_BACK && had) return true;
    return false;
  }

  bool tap(int x, int y) override {
    if (x >= LIST_W) { open(); return true; }
    int i = _nav.hit(y, _list_y, ROW_H, _count, _rows);
    if (i < 0) return false;
    if (i == _nav.sel) open();
    _nav.sel = i; capture();
    return true;
  }

  bool drag(int dy) override { if (!_nav.drag(dy, _count)) return false; capture(); return true; }

  void legend(Legend& l) override {
    l.enter("Node");
    if (_filter.empty()) { l.menu(); l.add(0, "A-Z", "Find"); }
    else l.back("Clear");
  }

  void commands(CmdSink& s) override {
    if (_count > 0) {
      const UNode& u = _n[_nav.sel];
      char label[40], nm[30], t[40];
      unodeLabel(u, label, sizeof(label));
      translate(nm, label, sizeof(nm));
      snprintf(t, sizeof(t), "Message %s", nm);
      s.add(1, t, "NODE");
      snprintf(t, sizeof(t), u.contact ? "Forget %s" : "Save %s as a contact", nm);
      s.add(2, t, "CONTACT", u.contact);
    }
    s.add(3, "This device's address", "VIEW");
  }

  void command(int id) override {
    if (id == 3) {
      static char L[4][56];
      const char* P[4];
      char addr[64];
      addressText(selfKey(), addr, sizeof(addr));
      size_t al = strlen(addr);
      snprintf(L[0], 56, "Others add this device with this address:");
      snprintf(L[1], 56, "%.*s", (int) (al > 24 ? 24 : al), addr);
      snprintf(L[2], 56, "%s", al > 24 ? addr + 24 : "");
      snprintf(L[3], 56, "Or send an advert: SPACE, then Advert.");
      for (int i = 0; i < 4; i++) P[i] = L[i];
      shell().info("THIS DEVICE", P, 4);
      return;
    }
    if (_count == 0) return;
    memcpy(s_ua_key, _n[_nav.sel].key, 32);
    if (id == 1) onUmshAction(NULL, UA_MESSAGE);
    else if (id == 2) onUmshAction(NULL, _n[_nav.sel].contact ? UA_FORGET : UA_SAVE);
    _fresh = false;
  }
};

View* meshView() { static UmshMeshView* v = makeBig<UmshMeshView>(); return v; }

}  // namespace r2

#endif  // RIFT_UMSH
