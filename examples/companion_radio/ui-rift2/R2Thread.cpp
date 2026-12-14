#include "R2App.h"
#include <helpers/UTF8Helpers.h>

// A conversation: one channel, one person, or one room.
//
// Set like a terminal rather than like a phone. Each message starts with its time
// and who said it and runs on from there, so a short reply is one line, not a
// name row and a body row - about twice as many messages on the panel as the
// classic history. What happened to a packet sits at the right of its first line:
// hops for something received, the delivery state for something sent.
//
// Rolling up walks a cursor back through the messages; ENTER on one offers what
// can be done with it - reply to its sender, message them directly, take the text
// back into the line. Left and right step to the neighbouring conversation while
// the line is empty and move the caret once it is not, so a stray roll in the
// middle of a sentence can no longer throw you out of it.

namespace r2 {

class ThreadView : public View {
  Conv _c;
  bool _have = false;
  Field _line;
  int _scroll = 0;           // pixels of older history pulled into view; 0 = newest
  int _cursor = -1;          // message under the cursor, counted back from the newest; -1 none
  bool _cursor_moved = false;
  char _title[48];
  int _hist_y0 = 0, _hist_y1 = 0;

  static const int TIME_W = 36;      // the clock column
  static const int GAP = 4;          // between messages

  int capacity() const {
    if (!_c.is_channel) return R2_MAX_TEXT;
    // MeshCore puts "<name>: " in front and truncates the lot, so a channel line
    // is shorter by the length of this node's own name.
    return riftChannelCapacity(R2_MAX_TEXT, nodeName());
  }

  bool mine(const RiftMsgLog::Entry* e) const { return riftConvSame(e->conv, _c.key); }

  int count() const {
    int n = 0;
    RiftMsgLog& log = msgLog();
    for (int b = 0; b < log.count; b++) { const RiftMsgLog::Entry* e = log.peek(b); if (e && mine(e)) n++; }
    return n;
  }

  // The nth message of this conversation, newest first.
  const RiftMsgLog::Entry* nth(int n) const {
    RiftMsgLog& log = msgLog();
    for (int b = 0; b < log.count; b++) {
      const RiftMsgLog::Entry* e = log.peek(b);
      if (e == NULL) break;
      if (!mine(e)) continue;
      if (n-- == 0) return e;
    }
    return NULL;
  }

  uint8_t roomLogin() const {
    RiftRepeaterSession& s = riftRepeater();
    if (!s.haveTarget() || memcmp(s.target(), _c.peer, RIFT_REP_KEY_LEN) != 0) return RIFT_LOGIN_NONE;
    return s.loginState();
  }

  // ---- one message, measured and drawn by the same code so the two cannot disagree
  struct Parts {
    char name[RIFT_SENDER_MAX * 2 + 4];
    char body[R2_MAX_TEXT * 2];
    char meta[16];
    Color name_col;
    int meta_tone;       // 0 plain, 1 ok, 2 warn
    bool own;
  };

  void parts(const RiftMsgLog::Entry* e, Parts* p) const {
    p->own = e->outgoing;
    p->meta[0] = 0; p->meta_tone = 0;
    const char* raw_body = e->msg;
    if (e->outgoing) {
      snprintf(p->name, sizeof(p->name), "You");
      p->name_col = theme.hi;
    } else if (e->conv.kind == RIFT_CONV_CHANNEL) {
      // Split on the raw text, before translation: the split refuses control
      // bytes in a name, and translation is what produces them.
      char sender[RIFT_SENDER_MAX];
      int skip = senderSplit(e->msg, sender, sizeof(sender));
      if (skip > 0) {
        raw_body = e->msg + skip;
        translate(p->name, sender, sizeof(p->name));
        p->name_col = identityInk(riftNameColour(sender));
      } else {
        p->name[0] = 0;
        p->name_col = theme.ink2;
      }
    } else {
      char nm[64];
      if (riftOriginName(e->origin, nm, sizeof(nm))) {
        translate(p->name, nm, sizeof(p->name));
        p->name_col = identityInk(riftNameColour(nm));
      } else { p->name[0] = 0; p->name_col = theme.ink2; }
    }
    translate(p->body, raw_body, sizeof(p->body));

    if (e->outgoing) {
      // delivered is asked before expected_ack: the log restores the first and
      // never the second, so the other order lost the check mark at every reboot.
      if (e->delivered) {
        // A trip that was not timed (an acknowledgment for a message sent before
        // a restart) is a check mark and no number, never a made-up one.
        if (e->trip_ms == RIFT_TRIP_UNKNOWN) snprintf(p->meta, sizeof(p->meta), R2_S_CHECK " delivered");
        else snprintf(p->meta, sizeof(p->meta), R2_S_CHECK " %u.%us", (unsigned) (e->trip_ms / 1000u),
                      (unsigned) ((e->trip_ms % 1000u) / 100u));
        p->meta_tone = 1;
      } else if (e->expected_ack != 0) {
        // subtract, never add: sent_at + timeout overflows at the millis wrap
        if (e->timeout_ms > 0 && nowMs() - e->sent_at_ms > e->timeout_ms) {
          snprintf(p->meta, sizeof(p->meta), "no ack"); p->meta_tone = 2;
        } else snprintf(p->meta, sizeof(p->meta), "sending" R2_S_ELLIP);
      }
    } else {
      int hops = 0; bool direct = false;
      if (riftOriginHops(e->origin, &hops, &direct)) {
        if (direct || hops == 0) snprintf(p->meta, sizeof(p->meta), "direct");
        else snprintf(p->meta, sizeof(p->meta), "%d hop%s", hops, hops == 1 ? "" : "s");
      }
    }
  }

  // Lays one message out from y downward. With g NULL it only measures. Returns
  // the height used, without the gap.
  int flow(Gfx* g, const Parts& p, int y, uint32_t ts) const {
    const int x_time = PAD, x_text = PAD + TIME_W;
    const int right = SCREEN_W - 10;
    int meta_w = p.meta[0] ? Gfx::textWidth(R2_SM, p.meta) + 8 : 0;
    int name_w = p.name[0] ? Gfx::textWidth(R2_BD, p.name) + 6 : 0;
    int w_rest = right - x_text;
    int w_first = w_rest - name_w - meta_w;
    if (w_first < 40) w_first = 40;

    int lines = 0, pos = 0;
    while (p.body[pos] != 0 || lines == 0) {
      int next = 0;
      int take = wrapLine(R2_MD, p.body + pos, lines == 0 ? w_first : w_rest, &next);
      if (g != NULL) {
        int ly = y + lines * LINE_H;
        if (lines == 0) {
          char tb[8];
          clockText(ts, tb, sizeof(tb));
          g->text(R2_SM, x_time, ly + 2, tb, theme.ink3);
          if (p.name[0]) g->text(R2_BD, x_text, ly, p.name, p.name_col);
          if (p.meta[0]) g->textRight(R2_SM, right, ly + 2, p.meta,
                                      p.meta_tone == 1 ? theme.ok : (p.meta_tone == 2 ? theme.warn : theme.ink3));
        }
        g->text(R2_MD, lines == 0 ? x_text + name_w : x_text, ly, p.body + pos, theme.ink, take);
      }
      lines++;
      if (next <= 0) break;
      pos += next;
    }
    return lines * LINE_H;
  }

  int composerLines(char* shown, int* starts, int* caret_line, int* caret_x, int w) const {
    char head[R2_FIELD_MAX + 1];
    memcpy(head, _line.buf, (size_t) _line.caret);
    head[_line.caret] = 0;
    translate(shown, head, R2_FIELD_MAX * 2);
    int caret_off = (int) strlen(shown);
    translate(shown, _line.buf, R2_FIELD_MAX * 2);
    int n = 0, pos = 0;
    *caret_line = 0; *caret_x = 0;
    do {
      int next = 0;
      int take = wrapLine(R2_MD, shown + pos, w, &next);
      starts[n] = pos;
      if (caret_off >= pos && (caret_off < pos + next || shown[pos + next] == 0 || next <= 0)) {
        if (caret_off <= pos + take || shown[pos + next] == 0 || next <= 0) {
          *caret_line = n;
          int upto = caret_off - pos;
          if (upto > take) upto = take;
          *caret_x = Gfx::textWidth(R2_MD, shown + pos, upto);
        } else {                       // the caret sits in the swallowed break space
          *caret_line = n + 1; *caret_x = 0;
        }
      }
      n++;
      if (next <= 0) break;
      pos += next;
    } while (shown[pos] != 0 && n < 15);
    starts[n] = (int) strlen(shown);
    if (*caret_line >= n) { starts[n] = (int) strlen(shown); n++; starts[n] = starts[n - 1]; }
    return n;
  }

  void stash() { if (_have) drafts().put(_c.key, _line.buf); }
  void loadDraft() {
    const char* d = drafts().get(_c.key);
    _line.set(d ? d : "", capacity());
    _line.nordic = true;
  }

  void sendChannelLine() {
    // The slot is checked against the channel this conversation was opened on. A
    // companion app can replace a slot's channel without passing through here,
    // and a line typed for one channel must not go out on another.
    if (!riftConvSame(channelConv(_c.channel_idx), _c.key)) {
      riftLogf("TX refused: slot %d is no longer %s", (int) _c.channel_idx, _c.name);
      shell().toast("This channel has changed - open it again", 2200, TOAST_WARN);
      stash();
      shell().go(SPACE_HOME);
      return;
    }
    // Cut on a code point, not a byte: the cap moves with the target, so a line
    // written for a person can be over a channel's budget.
    int cap = capacity();
    int n = (int) mesh::validUtf8PrefixLength(_line.buf, (size_t) cap);
    char sent[R2_MAX_TEXT + 1];
    memcpy(sent, _line.buf, (size_t) n);
    sent[n] = 0;
    if (!sendChannel(_c.channel_idx, sent, n)) {
      riftLogf("TX FAILED s%d %s", (int) _c.channel_idx, _c.name);
      shell().toast("Send failed", 1400, TOAST_WARN);
      return;
    }
    char origin[62];
    snprintf(origin, sizeof(origin), "to %s:", _c.name);
    msgLog().add(nowUtc(), _c.key, origin, sent, true);
    riftLogf("tx s%d %s: %s", (int) _c.channel_idx, _c.name, sent);
    sent_ok();
  }

  void sendDirectLine() {
    Contact ct;
    if (!contactByKey(_c.peer, RIFT_CONV_PEER_LEN, &ct)) { shell().toast("That contact is gone", 1400, TOAST_WARN); return; }
    // A room answers a stranger with silence, so an unlogged post sat at
    // "sending" and ended at "no ack". The login comes first; the line stays.
    if (ct.type == RIFT_ADV_ROOM) {
      uint8_t st = roomLogin();
      if (st == RIFT_LOGIN_WAITING) { shell().toast("Logging in - wait for the answer", 1500); return; }
      if (st != RIFT_LOGIN_OK) { riftLogf("room %s: login before post", _c.name); openRepeater(_c.peer, true); return; }
    }
    uint32_t ack = 0, timeout = 0;
    int res = sendDirect(_c.peer, _line.buf, &ack, &timeout);
    if (res == SEND_FAILED) {
      riftLogf("TX FAILED to %s", _c.name);
      shell().toast("Send failed", 1400, TOAST_WARN);
      return;
    }
    // The routing choice is said out loud: a stale stored path sends direct into
    // the void, and looks exactly like success until the ack never comes. An engine
    // that routes for itself is not credited with a route it did not report.
    shell().toast(res == SEND_QUEUED ? "Sending - the mark changes when it is acknowledged"
                  : res == SEND_FLOOD ? "Sent by flood - no stored route" : "Sent along the stored route", 1400);
    char origin[62];
    snprintf(origin, sizeof(origin), "to %s:", _c.name);
    riftLogf("tx %s %s: %s", res == SEND_FLOOD ? "flood" : "direct", _c.name, _line.buf);
    RiftMsgLog::Entry* e = msgLog().add(nowUtc(), riftConvDM(ct.key), origin, _line.buf, true);
    e->expected_ack = ack;
    e->sent_at_ms = nowMs();
    e->timeout_ms = timeout;
    sent_ok();
  }

  void sent_ok() {
    drafts().clear(_c.key);
    _line.set("", capacity());
    _line.nordic = true;
    _scroll = 0; _cursor = -1;
  }

  void step(int dir) {
    static Conv* list = (Conv*) bigAlloc(sizeof(Conv) * 80);
    int n = convList(list, 80, "");
    if (n < 2) return;
    int at = -1;
    for (int i = 0; i < n; i++) if (riftConvSame(list[i].key, _c.key)) { at = i; break; }
    if (at < 0) at = 0;
    at = (at + dir + n) % n;
    show(list[at]);
  }

  // ---- what can be done with the message under the cursor
  enum { ACT_REPLY = 1, ACT_DM, ACT_COPY, ACT_DETAILS, ACT_NEWEST };
  char _act_name[RIFT_SENDER_MAX];
  char _act_label[4][40];

  static void onAction(void* ctx, int id) { ((ThreadView*) ctx)->action(id); }

  void openActions() {
    const RiftMsgLog::Entry* e = nth(_cursor);
    if (e == NULL) return;
    MenuItem it[5];
    int n = 0;
    _act_name[0] = 0;
    if (!e->outgoing && e->conv.kind == RIFT_CONV_CHANNEL) senderSplit(e->msg, _act_name, sizeof(_act_name));
    if (_act_name[0]) {
      char shown[40];
      translate(shown, _act_name, sizeof(shown));
      snprintf(_act_label[0], sizeof(_act_label[0]), "Reply to %s", shown);
      it[n++] = { _act_label[0], ACT_REPLY, "@", false };
#ifndef RIFT_UMSH
      // Not on UMSH: a channel line names its sender and proves nothing of who
      // that is, and a direct message there goes to a whole key - chosen in MESH.
      if (contactNamed(_act_name)) {
        snprintf(_act_label[1], sizeof(_act_label[1]), "Message %s directly", shown);
        it[n++] = { _act_label[1], ACT_DM, "DM", false };
      }
#endif
    }
    it[n++] = { e->outgoing ? "Edit and send again" : "Copy into my line", ACT_COPY, "", false };
    it[n++] = { "Details", ACT_DETAILS, "", false };
    it[n++] = { "Jump to newest", ACT_NEWEST, "", false };
    shell().menu("MESSAGE", it, n, onAction, this);
  }

  void action(int id) {
    const RiftMsgLog::Entry* e = nth(_cursor);
    if (id == ACT_NEWEST || e == NULL) { _cursor = -1; _scroll = 0; return; }
    if (id == ACT_REPLY) {
      char at[RIFT_SENDER_MAX + 6];
      snprintf(at, sizeof(at), "@[%s] ", _act_name);
      if (!_line.insert(at)) shell().toast("No room in the line", 1200, TOAST_WARN);
      _cursor = -1; _scroll = 0;
    } else if (id == ACT_COPY) {
      const char* body = e->msg;
      if (!e->outgoing && e->conv.kind == RIFT_CONV_CHANNEL) body += senderSplit(e->msg, NULL, 0);
      char cut[R2_MAX_TEXT + 1];
      int n = (int) mesh::validUtf8PrefixLength(body, (size_t) capacity());
      memcpy(cut, body, (size_t) n); cut[n] = 0;
      _line.set(cut, capacity()); _line.nordic = true;
      _cursor = -1; _scroll = 0;
    } else if (id == ACT_DM) {
      // The contact table is searched by name: a channel message carries a name
      // and nothing else, which is all the mesh says about who spoke.
      // A name is only what a node calls itself: two that share one are not
      // guessed between.
      struct Find { const char* name; Contact hit; int n; } f = { _act_name, {}, 0 };
      contactsRecent([](void* c, const Contact& ct) {
        Find* fd = (Find*) c;
        if (strcmp(ct.name, fd->name) != 0) return;
        if (fd->n++ == 0) fd->hit = ct;
      }, &f);
      Conv c;
      if (f.n > 1) shell().toast("Several nodes have that name - choose in MESH", 1800, TOAST_WARN);
      else if (f.n == 1 && riftCanDirectMessage(f.hit.type) && convForPeer(f.hit.key, &c)) show(c);
      else shell().toast("Not someone this node can message", 1600, TOAST_WARN);
    } else if (id == ACT_DETAILS) {
      static char L[6][56];
      const char* P[6];
      int n = 0;
      uint32_t t = e->timestamp;
      if (riftClockPlausible(t)) {
        int y, mo, d, h, mi;
        riftCivilFromEpoch(localTime(t), &y, &mo, &d, &h, &mi);
        snprintf(L[n++], 56, "%s %04d-%02d-%02d %02d:%02d", e->outgoing ? "Sent" : "Received", y, mo, d, h, mi);
      } else snprintf(L[n++], 56, "%s with the clock unset", e->outgoing ? "Sent" : "Received");
      char who[64], shown[48];
      if (riftOriginName(e->origin, who, sizeof(who))) {
        translate(shown, who, sizeof(shown));
        snprintf(L[n++], 56, "%s %s", e->outgoing ? "To" : "Via", shown);
      }
      int hops = 0; bool direct = false;
      if (!e->outgoing && riftOriginHops(e->origin, &hops, &direct)) {
        if (direct) snprintf(L[n++], 56, "Arrived direct, no repeater between");
        else snprintf(L[n++], 56, "Arrived over %d hop%s", hops, hops == 1 ? "" : "s");
      }
      if (e->outgoing) {
        if (e->delivered) snprintf(L[n++], 56, "Acknowledged after %u.%us", (unsigned) (e->trip_ms / 1000u), (unsigned) ((e->trip_ms % 1000u) / 100u));
        else if (e->conv.kind == RIFT_CONV_CHANNEL) snprintf(L[n++], 56, "Channel messages are not acknowledged");
        else if (e->expected_ack == 0) snprintf(L[n++], 56, "No acknowledgement was recorded");
        else if (e->timeout_ms > 0 && nowMs() - e->sent_at_ms > e->timeout_ms)
          snprintf(L[n++], 56, "Not acknowledged - it may not have arrived");
        else snprintf(L[n++], 56, "Waiting for an acknowledgement");
      }
      snprintf(L[n++], 56, "%d bytes of text", (int) strlen(e->msg));
      for (int i = 0; i < n; i++) P[i] = L[i];
      shell().info("MESSAGE", P, n);
    }
  }

 public:
  void show(const Conv& c) {
    stash();
    _c = c;
    _have = true;
    _scroll = 0; _cursor = -1;
    loadDraft();
    shell().invalidate();
  }
  bool showing(const RiftConvKey& k) const { return _have && riftConvSame(_c.key, k); }

  const char* title() override {
    char nm[40];
    translate(nm, _c.name, sizeof(nm));
    if (_c.is_channel) {
      Channel ch;
      const char* sc = channelAt(_c.channel_idx, &ch) ? riftScopes().nameFor(_c.channel_idx, ch.fp) : NULL;
      if (sc != NULL) snprintf(_title, sizeof(_title), "%s  " R2_S_BULLET " %s", nm, sc);
      else snprintf(_title, sizeof(_title), "%s", nm);
    } else if (_c.is_room) {
      static const char* ST[] = { "no login", "logging in", "logged in", "refused", "no answer" };
      uint8_t st = roomLogin();
      snprintf(_title, sizeof(_title), "%.20s  " R2_S_BULLET " %s", nm, ST[st <= 4 ? st : 0]);
    } else snprintf(_title, sizeof(_title), "%s", nm);
    return _title;
  }

  Field* field() override { return &_line; }
  void onEnter() override { if (_have && _line.empty()) loadDraft(); }
  void onLeave() override { stash(); }

  int render(Gfx& g, const Rect& r) override {
    if (!_have) return 1000;
    _c.muted = convMuted(_c.key);

    // ---- the line, at the bottom, as tall as what is in it (to three lines)
    static char* shown = (char*) bigAlloc(R2_FIELD_MAX * 2 + 2);
    int starts[18], caret_line = 0, caret_x = 0;
    const int line_x = PAD + 14, line_w = SCREEN_W - line_x - 46;
    int n_lines = composerLines(shown, starts, &caret_line, &caret_x, line_w);
    int vis = n_lines > 3 ? 3 : n_lines;
    int first = caret_line - (vis - 1);
    if (first < 0) first = 0;
    if (first > n_lines - vis) first = n_lines - vis;
    const int comp_h = vis * LINE_H + 7;
    const int comp_y = r.bottom() - comp_h;

    // ---- history, bottom-up, clipped to its own band
    const int top = r.y + 1, bottom = comp_y - 2;
    _hist_y0 = top; _hist_y1 = bottom;
    const int view_h = bottom - top;
    RiftMsgLog& log = msgLog();
    static Parts* pp = (Parts*) bigAlloc(sizeof(Parts));
    Parts& p = *pp;

    int total = 0, n_msgs = 0, cur_top = 0, cur_bot = 0;
    for (int b = 0; b < log.count; b++) {
      const RiftMsgLog::Entry* e = log.peek(b);
      if (e == NULL) break;
      if (!mine(e)) continue;
      parts(e, &p);
      int h = flow(NULL, p, 0, 0) + GAP;
      if (n_msgs == _cursor) { cur_bot = total; cur_top = total + h; }
      total += h; n_msgs++;
    }
    if (_cursor >= n_msgs) _cursor = n_msgs - 1;
    int max_scroll = total > view_h ? total - view_h : 0;
    if (_cursor >= 0 && _cursor_moved) {
      // bring the message under the cursor wholly into view
      if (cur_bot - _scroll < 0) _scroll = cur_bot;
      if (cur_top - _scroll > view_h) _scroll = cur_top - view_h;
    }
    _cursor_moved = false;
    if (_scroll > max_scroll) _scroll = max_scroll;
    if (_scroll < 0) _scroll = 0;

    // Read means: on screen, nothing over it, and at the newest. Anything else
    // leaves the mark alone so it is still there when the view comes back.
    if (_scroll == 0 && !shell().sheetUp() && unread().count(_c.key) > 0) {
      unread().clear(_c.key);
      convRead(_c.key);
    }

    g.clip(0, top, SCREEN_W, view_h);
    int y = bottom + _scroll, idx = 0;
    for (int b = 0; b < log.count; b++) {
      const RiftMsgLog::Entry* e = log.peek(b);
      if (e == NULL) break;
      if (!mine(e)) continue;
      parts(e, &p);
      int h = flow(NULL, p, 0, 0);
      y -= h + GAP;
      if (y + h < top) break;
      if (y <= bottom) {
        bool cur = (idx == _cursor);
        if (cur) g.fill(0, y - 2, SCREEN_W - 6, h + 3, theme.panel);
        // Own messages carry a bar down the edge rather than sitting on the right:
        // right alignment costs half the width of every line, this costs two pixels.
        if (p.own) g.fill(0, y, 2, h, theme.ink);
        if (cur) g.fill(0, y - 2, 3, h + 3, theme.accent);
        flow(&g, p, y, e->timestamp);
      }
      idx++;
    }
    g.clip(r);
    g.thumb(SCREEN_W - 3, top, view_h, total - view_h - _scroll < 0 ? 0 : total - view_h - _scroll, total, view_h);

    if (n_msgs == 0) {
      char nm[40], what[64];
      translate(nm, _c.name, sizeof(nm));
      snprintf(what, sizeof(what), _c.is_channel ? "Nothing on %s yet" : "Nothing with %s yet", nm);
      Rect e = { 0, (int16_t) top, SCREEN_W, (int16_t) view_h };
      drawEmpty(g, e, what, "Type a line below - ENTER sends it.");
    }

    // ---- draw the line
    g.hline(0, comp_y, SCREEN_W, theme.line);
    g.slab(PAD - 2, comp_y + 4, 10, LINE_H - 2, theme.accent, 1, 1);
    if (_line.empty()) {
      g.text(R2_MD, line_x, comp_y + 4, _c.is_channel ? "message the channel" : "write a message", theme.ink3);
      g.fill(line_x, comp_y + 5, 2, LINE_H - 3, theme.hi);
    } else {
      for (int i = 0; i < vis; i++) {
        int li = first + i;
        int len = starts[li + 1] - starts[li];
        g.text(R2_MD, line_x, comp_y + 4 + i * LINE_H, shown + starts[li], theme.ink, len);
        if (li == caret_line) g.fill(line_x + caret_x, comp_y + 5 + i * LINE_H, 2, LINE_H - 3, theme.hi);
      }
      // How close the line is to what MeshCore will carry: quiet while there is
      // room, plain for the last ten, a warning at the cap.
      char cnt[12];
      int cap = capacity();
      snprintf(cnt, sizeof(cnt), "%d/%d", _line.len, cap);
      g.textRight(R2_SM, SCREEN_W - PAD, comp_y + comp_h - 14, cnt,
                  _line.len >= cap ? theme.warn : (_line.len >= cap - 10 ? theme.ink : theme.ink3));
    }
    return 1000;
  }

  bool key(uint8_t k) override {
    if (!_have) return false;
    if (k == K_ENTER) {
      if (!_line.empty()) { if (_c.is_channel) sendChannelLine(); else sendDirectLine(); }
      else if (_cursor >= 0) openActions();
      return true;
    }
    if (k == K_UP)   { int n = count(); if (_cursor + 1 < n) { _cursor++; _cursor_moved = true; } return true; }
    if (k == K_DOWN) { if (_cursor >= 0) { _cursor--; _cursor_moved = true; if (_cursor < 0) _scroll = 0; } return true; }
    if ((k == K_LEFT || k == K_RIGHT) && _line.empty()) { step(k == K_LEFT ? -1 : 1); return true; }
    if (k == K_ESC) { _line.set("", capacity()); _line.nordic = true; return true; }
    if (_line.key(k, nowMs())) return true;
    return false;      // BACKSPACE on an empty line: back to HOME
  }

  bool drag(int dy) override {
    // Follows the finger by the pixel; dragging down pulls older messages in.
    _scroll += dy;
    if (_scroll < 0) _scroll = 0;
    _cursor = -1;
    return true;
  }

  void legend(Legend& l) override {
    if (!_line.empty()) { l.enter("Send"); l.back("Delete"); l.add(K_LEFT, R2_S_ARR_LR, "Caret"); return; }
    if (_cursor >= 0) { l.enter("Message"); l.add(K_DOWN, R2_S_ARR_UD, "Step"); l.menu(); l.back(); return; }
    l.add(K_UP, R2_S_ARR_U, "History"); l.add(K_RIGHT, R2_S_ARR_LR, "Next"); l.menu(); l.back("Home");
  }

  void commands(CmdSink& s) override {
    if (!_have) return;
    int32_t la, lo; int sats;
    if (gpsPresent() && gpsFix(&la, &lo, &sats)) s.add(10, "Put my position in the line", "GPS");
    if (_c.is_channel) {
      s.add(1, _c.muted ? "Unmute this channel" : "Mute this channel", "CHANNEL");
      if (hasCap(CAP_PATHS)) s.add(2, "Region scope", "CHANNEL");     // flood scopes are MeshCore's
      if (_c.channel_idx != 0 && hasCap(CAP_NEW_CHANNEL)) s.add(3, "Remove this channel", "CHANNEL", true);
    } else {
      s.add(4, _c.is_room ? "Room: log in, status" : "About this node", "NODE");
    }
    if (_scroll > 0 || _cursor >= 0) s.add(5, "Jump to newest", "");
  }

  void command(int id) override {
    if (id == 1) toggleChannelMute(_c.channel_idx);
    else if (id == 2) flowChannelScope(_c.channel_idx);
    else if (id == 3) flowRemoveChannel(_c.channel_idx);
    else if (id == 4) { if (_c.is_room) openRepeater(_c.peer, false); else openNodeActions(_c.peer); }
    else if (id == 5) { _scroll = 0; _cursor = -1; }
    else if (id == 10) {
      int32_t la, lo; int sats;
      if (gpsFix(&la, &lo, &sats)) {
        char t[40];
        snprintf(t, sizeof(t), "%s%ld.%05ld,%s%ld.%05ld ", la < 0 ? "-" : "", (long) (labs(la) / 1000000L), (long) ((labs(la) % 1000000L) / 10),
                 lo < 0 ? "-" : "", (long) (labs(lo) / 1000000L), (long) ((labs(lo) % 1000000L) / 10));
        if (!_line.insert(t)) shell().toast("No room in the line", 1200, TOAST_WARN);
      }
    }
  }
};

static ThreadView* thread() { static ThreadView* v = makeBig<ThreadView>(); return v; }

bool threadShowing(const RiftConvKey& k) {
  return shell().current() == thread() && thread()->showing(k);
}

void openThread(const Conv& c) {
  thread()->show(c);
  if (shell().current() == thread()) return;
  // A conversation always sits one level under HOME, so BACKSPACE from it goes
  // somewhere predictable wherever it was opened from.
  if (shell().space() != SPACE_HOME || shell().depth() > 0) shell().go(SPACE_HOME);
  shell().push(thread());
}

}  // namespace r2
