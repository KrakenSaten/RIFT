#include "R2App.h"

namespace r2 {

Config cfg;

// ---- services ------------------------------------------------------------------
// Function-local statics, like every other RIFT service: constructed on first use,
// so nothing here depends on the order translation units are initialised in.
// The message log stays in internal RAM, where the classic build had it: it is
// written to flash straight from its own memory, and a write whose source is in
// PSRAM is bounced through a 32-byte buffer - several hundred flash operations
// for one save, on a loop with no watchdog.
#ifdef RIFT_UMSH
// On a UMSHNO engine the history is UMSHNO's, stored by the engine as messages
// arrive; this log is only its view, never written to flash, so the reason above
// does not apply and its 25 KB go to PSRAM, out of the engine's internal RAM.
RiftMsgLog& msgLog() { static RiftMsgLog* l = makeBig<RiftMsgLog>(); return *l; }
#else
RiftMsgLog& msgLog() { static RiftMsgLog l; return l; }
#endif
RiftUnread& unread() { static RiftUnread u; return u; }
RiftDrafts& drafts() { static RiftDrafts* d = makeBig<RiftDrafts>(); return *d; }

// ---- time ----------------------------------------------------------------------
uint32_t localTime(uint32_t utc) { return riftLocalFromUtc(utc, cfg.tz_quarters); }

void clockText(uint32_t utc, char* out, size_t n) {
  if (!riftClockPlausible(utc)) { snprintf(out, n, "--:--"); return; }
  uint32_t t = localTime(utc);
  snprintf(out, n, "%02u:%02u", (unsigned) ((t / 3600u) % 24u), (unsigned) ((t / 60u) % 60u));
}

void ageText(uint32_t ms_since, char* out, size_t n) { riftFormatAge(ms_since, out, n); }

// ---- settings ------------------------------------------------------------------
//
// Every section is "a count, then that many records", and the reader stops when
// the file runs out. That is the bargain the classic file made each time it grew:
// an older file still loads everything it has, and nothing needs a version bump.
// The RIFT 2 section is last and tagged, so a reader that does not know it skips
// nothing it needed.
#define R2_CFG_WATCH_NAME 24

static uint8_t s_legacy_popup = 0;

int configEncode(uint8_t* b, int max) {
  int n = 0;
  #define PUT(v)  do { if (n >= max) return -1; b[n++] = (uint8_t) (v); } while (0)
  #define PUTN(p, len) do { if (n + (int) (len) > max) return -1; memcpy(b + n, (p), (len)); n += (int) (len); } while (0)

  RiftSettings st;
  st.day_mode = (cfg.theme == THEME_DAY);
  st.always_on = cfg.always_on;
  st.radar_src = radarSource();
  st.sound_on = cfg.sound_on;
  st.popup_on = s_legacy_popup != 0;
  st.migrated = false;
  PUT('R'); PUT('S'); PUT(RIFT_SETTINGS_VERSION); PUT(riftEncodeSettings(st));

  int nw = radarWatchCount();
  PUT(nw);
  for (int i = 0; i < nw; i++) {
    RfWatched w;
    if (!radarWatchGet(i, &w)) memset(&w, 0, sizeof(w));
    PUTN(w.key, 6);
    PUT(w.is_wifi ? 1 : 0);
    char nm[R2_CFG_WATCH_NAME];
    memset(nm, 0, sizeof(nm));
    snprintf(nm, sizeof(nm), "%s", w.name);
    PUTN(nm, sizeof(nm));
  }

  RiftScopeTable& sc = riftScopes();
  PUT(sc.count());
  for (int i = 0; i < sc.count(); i++) {
    uint32_t fp = sc.at(i).channel_fp;
    PUT(sc.at(i).channel_idx);
    PUTN(&fp, 4);
    PUTN(sc.at(i).name, RIFT_SCOPE_NAME_MAX);
  }

  PUT((int8_t) cfg.tz_quarters);

  RiftMuteTable& mt = riftMutes();
  PUT(mt.count());
  for (int i = 0; i < mt.count(); i++) {
    uint32_t fp = mt.at(i).channel_fp;
    PUT(mt.at(i).channel_idx);
    PUTN(&fp, 4);
  }

  RiftFavourites& fv = riftFavs();
  PUT(fv.n);
  for (int i = 0; i < fv.n; i++) PUTN(fv.keys[i], RIFT_FAV_KEY_LEN);

  // RIFT 2's own section: tag, length, then fields. A field added later goes on
  // the end and the length says whether a given file has it.
  PUT('R'); PUT('2'); PUT(2);
  PUT(cfg.theme);
  PUT((cfg.legend_on ? 1 : 0) | (cfg.onboarded ? 2 : 0) | (cfg.banner_on ? 4 : 0));
  #undef PUT
  #undef PUTN
  return n;
}

bool configDecode(const uint8_t* b, int len) {
  int p = 0;
  #define HAVE(k) (p + (int) (k) <= len)
  if (!HAVE(4) || b[0] != 'R' || b[1] != 'S') return false;
  RiftSettings st;
  if (!riftDecodeSettings(b[2], b[3], &st)) return false;
  p = 4;
  cfg.theme = st.day_mode ? THEME_DAY : THEME_NIGHT;
  cfg.always_on = st.always_on;
  cfg.sound_on = st.sound_on;
  s_legacy_popup = st.popup_on ? 1 : 0;
  radarSetSource(st.radar_src);

  // Each table is reset and refilled through its own set()/add(), which validate
  // and replace: a truncated or hand-edited count cannot write past an array or
  // leave two records for one slot.
  radarWatchReset();
  riftScopes().reset();
  riftMutes().reset();
  riftFavs().reset();
  cfg.tz_quarters = 0;

  if (HAVE(1)) {
    int nw = b[p++];
    for (int i = 0; i < nw; i++) {
      if (!HAVE(6 + 1 + R2_CFG_WATCH_NAME)) return true;      // truncated: keep what arrived
      char nm[R2_CFG_WATCH_NAME];
      memcpy(nm, b + p + 7, sizeof(nm));
      nm[sizeof(nm) - 1] = 0;
      radarWatchRestore(b + p, b[p + 6] != 0, nm);
      p += 6 + 1 + R2_CFG_WATCH_NAME;
    }
  }
  if (HAVE(1)) {
    int ns = b[p++];
    for (int i = 0; i < ns; i++) {
      if (!HAVE(1 + 4 + RIFT_SCOPE_NAME_MAX)) return true;
      uint32_t fp;
      memcpy(&fp, b + p + 1, 4);
      char nm[RIFT_SCOPE_NAME_MAX];
      memcpy(nm, b + p + 5, sizeof(nm));
      nm[sizeof(nm) - 1] = 0;
      riftScopes().set(b[p], fp, nm);
      p += 1 + 4 + RIFT_SCOPE_NAME_MAX;
    }
  }
  if (HAVE(1)) {
    int tz = (int8_t) b[p++];
    if (riftTzValid(tz)) cfg.tz_quarters = tz;
  }
  if (HAVE(1)) {
    int nm = b[p++];
    for (int i = 0; i < nm; i++) {
      if (!HAVE(5)) return true;
      uint32_t fp;
      memcpy(&fp, b + p + 1, 4);
      riftMutes().set(b[p], fp, true);
      p += 5;
    }
  }
  if (HAVE(1)) {
    int nf = b[p++];
    for (int i = 0; i < nf; i++) {
      if (!HAVE(RIFT_FAV_KEY_LEN)) return true;
      riftFavs().add(b + p);
      p += RIFT_FAV_KEY_LEN;
    }
  }
  if (HAVE(3) && b[p] == 'R' && b[p + 1] == '2') {
    int n = b[p + 2];
    p += 3;
    if (n >= 1 && HAVE(1) && b[p] < THEME_COUNT) cfg.theme = b[p];
    if (n >= 2 && HAVE(2)) {
      cfg.legend_on = (b[p + 1] & 1) != 0;
      cfg.onboarded = (b[p + 1] & 2) != 0;
      cfg.banner_on = (b[p + 1] & 4) != 0;
    }
  }
  #undef HAVE
  return true;
}

#define R2_CFG_MAX 1100
static uint8_t* cfgBuf() { static uint8_t* b = (uint8_t*) bigAlloc(R2_CFG_MAX); return b; }

void configLoad() {
  int n = settingsRead(cfgBuf(), R2_CFG_MAX);
  if (n > 0) configDecode(cfgBuf(), n);
  shell().applyTheme(cfg.theme);
}

void configSave() {
  int n = configEncode(cfgBuf(), R2_CFG_MAX);
  if (n <= 0 || !settingsWrite(cfgBuf(), n)) riftLogf("SETTINGS WRITE FAILED");
}

// ---- conversations -------------------------------------------------------------
RiftConvKey channelConv(int idx) {
  Channel ch;
  // An empty slot is unknown, and unknown never equals unknown - so nothing
  // matches it, where a slot-only key would have been a wildcard.
  if (idx < 0 || !channelAt(idx, &ch)) return riftConvUnknown();
  return riftConvChannel((uint8_t) idx, ch.fp);
}

bool convMuted(const RiftConvKey& k) {
  return k.kind == RIFT_CONV_CHANNEL && riftMutes().isMuted(k.channel_idx, k.channel_fp);
}

// The newest message in a conversation, as one drawable line; and its time.
static void fillLatest(Conv* c) {
  c->last_ts = 0;
  c->preview[0] = 0;
  c->has_history = false;
  RiftMsgLog& log = msgLog();
  for (int back = 0; back < log.count; back++) {
    const RiftMsgLog::Entry* e = log.peek(back);
    if (e == NULL) break;
    if (!riftConvSame(e->conv, c->key)) continue;
    c->last_ts = e->timestamp;
    c->has_history = true;
    char raw[R2_MAX_TEXT + 8];
    if (e->outgoing) snprintf(raw, sizeof(raw), "You: %s", e->msg);
    else             snprintf(raw, sizeof(raw), "%s", e->msg);
    translate(c->preview, raw, sizeof(c->preview));
    return;
  }
}

static void fillState(Conv* c) {
  c->unread = unread().count(c->key);
  c->has_draft = drafts().has(c->key);
  c->muted = convMuted(c->key);
  fillLatest(c);
}

bool convForChannel(int idx, Conv* out) {
  Channel ch;
  if (!channelAt(idx, &ch)) return false;
  memset(out, 0, sizeof(*out));
  out->is_channel = true;
  out->channel_idx = (uint8_t) idx;
  snprintf(out->name, sizeof(out->name), "%s", ch.name);
  out->key = riftConvChannel((uint8_t) idx, ch.fp);
  fillState(out);
  return true;
}

bool convForPeer(const uint8_t* key, Conv* out) {
  Contact ct;
  if (!contactByKey(key, RIFT_CONV_PEER_LEN, &ct)) return false;
  memset(out, 0, sizeof(*out));
  out->is_channel = false;
  memcpy(out->peer, ct.key, RIFT_CONV_PEER_LEN);
  snprintf(out->name, sizeof(out->name), "%s", ct.name);
  out->is_room = (ct.type == RIFT_ADV_ROOM);
  out->key = riftConvDM(ct.key);
  fillState(out);
  return true;
}

struct ConvFill { Conv* dest; int max; int n; const char* filter; };

static bool convHasPeer(const ConvFill& f, const uint8_t* key) {
  for (int i = 0; i < f.n; i++) {
    if (!f.dest[i].is_channel && memcmp(f.dest[i].peer, key, RIFT_CONV_PEER_LEN) == 0) return true;
  }
  return false;
}

static void convVisit(void* ctx, const Contact& c) {
  ConvFill* f = (ConvFill*) ctx;
  if (f->n >= f->max) return;
  if (c.name[0] == 0 || !riftCanDirectMessage(c.type)) return;
  if (!riftContainsFold(c.name, f->filter)) return;
  if (convHasPeer(*f, c.key)) return;
  if (convForPeer(c.key, &f->dest[f->n])) f->n++;
}

int convList(Conv* dest, int max, const char* filter) {
  ConvFill f = { dest, max, 0, filter ? filter : "" };
  const bool filtering = f.filter[0] != 0;

  // Channels in slot order: a list whose positions can be learned is worth more
  // than one ranked by traffic.
  for (int i = 0; i < channelSlots() && f.n < max; i++) {
    Channel ch;
    if (!channelAt(i, &ch)) continue;
    if (filtering && !riftContainsFold(ch.name, f.filter)) continue;
    if (convForChannel(i, &dest[f.n])) f.n++;
  }
  int first_dm = f.n;

  // Conversations you have, before people you merely could write to. Being heard
  // recently is not the same as being someone you are talking to.
  RiftMsgLog& log = msgLog();
  for (int back = 0; back < log.count && f.n < max; back++) {
    const RiftMsgLog::Entry* e = log.peek(back);
    if (e == NULL) break;
    if (e->conv.kind != RIFT_CONV_DM) continue;
    if (convHasPeer(f, e->conv.peer)) continue;
    Contact ct;
    if (!contactByKey(e->conv.peer, RIFT_CONV_PEER_LEN, &ct)) continue;
    if (!riftCanDirectMessage(ct.type)) continue;
    if (filtering && !riftContainsFold(ct.name, f.filter)) continue;
    if (convForPeer(ct.key, &dest[f.n])) f.n++;
  }

  // Everybody else only when asked for by name. Three hundred contacts with
  // nothing said to them are not a conversation list.
  if (filtering) contactsRecent(convVisit, &f);

  // Direct rows by newest message; the stable sort keeps the mesh's own order
  // among the ones that have none.
  for (int i = first_dm + 1; i < f.n; i++) {
    Conv tmp = dest[i];
    int j = i - 1;
    while (j >= first_dm && dest[j].last_ts < tmp.last_ts) { dest[j + 1] = dest[j]; j--; }
    dest[j + 1] = tmp;
  }
  return f.n;
}

bool convNewestUnread(Conv* out) {
  RiftUnread& u = unread();
  // mark() moves a conversation to the end when it gets a message, so the last
  // one that still names a live conversation is the most recent.
  for (int i = u.n - 1; i >= 0; i--) {
    const RiftConvKey& k = u.keys[i];
    if (k.kind == RIFT_CONV_CHANNEL && convForChannel(k.channel_idx, out)) return true;
    if (k.kind == RIFT_CONV_DM && convForPeer(k.peer, out)) return true;
  }
  return false;
}

// ---- message rows --------------------------------------------------------------
int senderSplit(const char* text, char* out, int out_sz) {
  int first = riftChannelSenderNth(text, 0, out, out_sz);
  if (first <= 0) return 0;
  if (riftChannelSenderNth(text, 1, NULL, 0) <= 0) return first;   // unambiguous
  // "Ops: North: hello" - take the first split that names a contact we hold.
  for (int nth = 0; nth < 3; nth++) {
    char cand[RIFT_SENDER_MAX];
    int skip = riftChannelSenderNth(text, nth, cand, sizeof(cand));
    if (skip <= 0) break;
    if (contactNamed(cand)) {
      if (out != NULL && out_sz > 0) snprintf(out, (size_t) out_sz, "%s", cand);
      return skip;
    }
  }
  return first;
}

Color identityInk(Color c) {
  if (c == RIFT_CHAN_COL_NONE) return theme.ink2;
  return c;
}

Color entryColour(const RiftMsgLog::Entry* e) {
  if (e == NULL) return RIFT_CHAN_COL_NONE;
  if (e->conv.kind == RIFT_CONV_CHANNEL) {
    Color c = riftChannelColour(e->conv.channel_idx);
    if (c != RIFT_CHAN_COL_NONE) return c;
  }
  char name[64];
  if (!riftOriginName(e->origin, name, sizeof(name))) return RIFT_CHAN_COL_NONE;
  return riftNameColour(name);
}

void routeText(const uint8_t* path, uint8_t path_len, char* out, size_t n, int* ambiguous) {
  out[0] = 0;
  if (ambiguous) *ambiguous = 0;
  int hops = (int) hopCount(path_len);
  int hsz = (int) hashSize(path_len);
  if (path_len == RIFT_PATH_UNKNOWN || hops == 0 || hsz == 0) return;
  size_t used = 0;
  for (int k = 0; k < hops; k++) {
    char resolved[32], shown[40];
    const char* label = "?";
    int via = resolveHash(&path[k * hsz], (uint8_t) hsz, resolved, sizeof(resolved));
    if (via == RIFT_RESOLVE_AMBIGUOUS) { if (ambiguous) (*ambiguous)++; }
    else if (via == RIFT_RESOLVE_UNIQUE) { translate(shown, resolved, sizeof(shown)); label = shown; }
    size_t need = strlen(label) + (used ? 3 : 0);
    if (used + need + 5 >= n) { snprintf(out + used, n - used, " " R2_S_ELLIP); return; }
    if (used) { memcpy(out + used, " " R2_S_ARR_R " ", 3); used += 3; }
    memcpy(out + used, label, strlen(label));
    used += strlen(label);
    out[used] = 0;
  }
}

// ---- incoming ------------------------------------------------------------------
bool threadShowing(const RiftConvKey& k);    // R2Thread.cpp

bool appIncoming(uint8_t path_len, const char* from_name, const char* text,
                 uint8_t conv_kind, uint8_t channel_idx, const uint8_t* peer, bool hops_known) {
  RiftConvKey conv = riftConvUnknown();
  if (conv_kind == RIFT_CONV_CHANNEL) conv = channelConv(channel_idx);
  else if (conv_kind == RIFT_CONV_DM && peer != NULL) conv = riftConvDM(peer);

  char origin[62];
  // path_len is Packet's encoding, not a count; 0xFF is "no path", which is a
  // direct message and not sixty-three hops.
  if (!hops_known) snprintf(origin, sizeof(origin), "%s:", from_name);
  else if (path_len == 0xFF) snprintf(origin, sizeof(origin), "(D) %s:", from_name);
  else snprintf(origin, sizeof(origin), "(%d) %s:", (int) hopCount(path_len), from_name);
  msgLog().add(nowUtc(), conv, origin, text, false);
  if (!hops_known) riftLogf("rx %s %s", origin, text);
  else if (path_len == 0xFF) riftLogf("rx direct %s: %s", origin, text);
  else riftLogf("rx %dh %s: %s", (int) hopCount(path_len), origin, text);

  // Marked for every message; the conversation on screen takes its own mark back
  // on the next frame. One rule - what is displayed is read - instead of two.
  unread().mark(conv);

  const bool muted = convMuted(conv);
  if (cfg.banner_on && !muted && !threadShowing(conv)) {
    char who[40], body[100];
    Color col = theme.hi;
    if (conv_kind == RIFT_CONV_CHANNEL) {
      char nm[36];
      translate(nm, from_name, sizeof(nm));
      snprintf(who, sizeof(who), "%s", nm);
      Color cc = riftChannelColour(channel_idx);
      if (cc != RIFT_CHAN_COL_NONE) col = cc;
    } else {
      translate(who, from_name, sizeof(who));
      Color nc = riftNameColour(from_name);
      if (nc != RIFT_CHAN_COL_NONE) col = nc;
    }
    translate(body, text, sizeof(body));
    shell().banner(who, body, col);
  }
  shell().invalidate();
  return !muted;
}

void appDelivered(uint32_t ack_hash, uint32_t trip_ms) {
  msgLog().markDelivered(ack_hash, trip_ms);
#ifdef RIFT_UMSH
  // A long UMSH message is several lines sharing one ticket: each is marked,
  // until none is left waiting.
  for (int left = 1; left > 0 && ack_hash != 0;) {
    left = 0;
    for (int b = 0; b < msgLog().count; b++) {
      const RiftMsgLog::Entry* e = msgLog().peek(b);
      if (e != NULL && e->outgoing && !e->delivered && e->expected_ack == ack_hash) { left = 1; break; }
    }
    if (left) msgLog().markDelivered(ack_hash, trip_ms);
  }
#endif
  shell().invalidate();
}

void appUnacknowledged(uint32_t ack_hash) {
  if (ack_hash == 0) return;
  RiftMsgLog& log = msgLog();
  for (int b = 0; b < log.count; b++) {
    RiftMsgLog::Entry* e = &log.entries[log.count - 1 - b];
    if (!e->outgoing || e->delivered || e->expected_ack != ack_hash) continue;
    // The thread's "no ack" is a deadline that has passed: this one has, now, by
    // the engine's word rather than a guess made when it was sent.
    e->timeout_ms = 1;
    e->sent_at_ms = nowMs() - 2;
    if (!e->timeout_logged) {
      char who[40];
      riftLogf("no ack from %s", riftOriginName(e->origin, who, sizeof(who)) ? who : "?");
    }
    e->timeout_logged = true;
  }
  shell().invalidate();
}

void appAnnounced(int outcome) {
  const char* t = outcome == ANNOUNCED_SENT ? "Advert transmitted"
                : outcome == ANNOUNCED_NOT_SENT ? "Advert not transmitted"
                : "Advert queued - no word it went out";
  riftLogf("announce: %s", t);
  shell().toast(t, outcome == ANNOUNCED_SENT ? 1800 : 3000, outcome == ANNOUNCED_SENT ? TOAST_OK : TOAST_WARN);
  shell().invalidate();
}

void appNear(const char* name, bool is_wifi) {
  char msg[56], shown[32];
  translate(shown, (name != NULL && name[0]) ? name : "device", sizeof(shown));
  snprintf(msg, sizeof(msg), "Near: %s", shown);
  // Longer than any other toast: this one is the point of the feature, and the
  // screen may only just have come on.
  shell().toast(msg, 5000, TOAST_WARN);
  if (cfg.sound_on) sound(SND_NEAR);
  riftLogf("watch NEAR %s %s", is_wifi ? "wifi" : "ble", name ? name : "");
}

void appTick() {
  static uint32_t next_slow = 0;
  static bool tropo_was = false;
  uint32_t now = nowMs();

  RiftTropo& tr = riftTropoState();
  riftTropoTick(&tr, now);
  if (tr.active != tropo_was) {
    tropo_was = tr.active;
    if (tr.active) {
      riftLogf("TROPO open: %d deep, peak %d hops", (int) tr.deep_count, (int) tr.peak_hops);
      shell().toast("Tropo opening - unusually deep routes", 3000, TOAST_WARN);
    } else {
      riftLogf("TROPO closed");
    }
  }

  // Serviced here, not from a screen: a state machine that only advances while
  // it is drawn stops when its screen is closed.
  if (riftRepeater().checkTimeout()) { riftLogf("repeater: no answer"); shell().invalidate(); }

  if (msgLog().dueToSave(now)) msgLog().save();
  if (riftDue(now, next_slow)) {
    next_slow = now + 4000;
    msgLog().logTimeouts();
  }
  shell().tick();
}

void appBegin(Gfx* g) {
  shell().begin(g);
  shell().setRoot(SPACE_HOME, homeView());
  shell().setRoot(SPACE_MESH, meshView());
  shell().setRoot(SPACE_SCAN, scanView());
  shell().setRoot(SPACE_SYSTEM, systemView());
  configLoad();
  msgLog().load();
  shell().go(SPACE_HOME);
  if (!cfg.onboarded) openOnboarding();
}

}  // namespace r2
