/*
 * An engine that does nothing, for one purpose: linking RIFT 2's UMSHNO kit into a
 * complete Xtensa image with no C library and no C++ runtime, to prove that what
 * r2_umsh_abi.h declares is everything the kit needs from an engine. Every symbol
 * the link reports missing is a dependency the ABI does not admit to.
 *
 * Not a test double for behaviour: tools/rift2/sim/umsh/ has that.
 */
#include "../../examples/companion_radio/ui-rift2/umsh/r2_umsh_abi.h"

uint32_t r2u_abi_version(void) { return R2U_ABI_VERSION; }
uint32_t r2u_now_ms(void) { return 0; }
uint32_t r2u_now_utc(void) { return 0; }
bool     r2u_set_utc(uint32_t s) { (void) s; return false; }
void*    r2u_big_alloc(size_t n) { (void) n; return 0; }
uint32_t r2u_free_heap_kb(void) { return 0; }
size_t   r2u_node_name(char* o, size_t c) { (void) o; (void) c; return 0; }
bool     r2u_set_node_name(const char* n) { (void) n; return false; }
bool     r2u_self_key(uint8_t o[32]) { (void) o; return false; }
size_t   r2u_engine_version(char* o, size_t c) { (void) o; (void) c; return 0; }
bool     r2u_radio(struct r2u_radio* o) { (void) o; return false; }
int      r2u_profile_count(void) { return 0; }
bool     r2u_profile_name(int i, char* o, size_t c) { (void) i; (void) o; (void) c; return false; }
int      r2u_profile_current(void) { return -1; }
bool     r2u_set_profile(int i) { (void) i; return false; }
bool     r2u_set_radio_enabled(bool on) { (void) on; return false; }
uint32_t r2u_rx_count(void) { return 0; }
uint32_t r2u_last_rx_ms(void) { return 0; }
float    r2u_last_rssi(void) { return 0; }
float    r2u_last_snr(void) { return 0; }
int      r2u_channel_count(void) { return 0; }
bool     r2u_channel_at(int i, char* n, size_t c, uint32_t* f) { (void) i; (void) n; (void) c; (void) f; return false; }
bool     r2u_send_channel(int i, const char* t, size_t l) { (void) i; (void) t; (void) l; return false; }
int      r2u_node_count(void) { return 0; }
bool     r2u_node_at(int i, struct r2u_node* o) { (void) i; (void) o; return false; }
bool     r2u_node_find(const uint8_t k[32], struct r2u_node* o) { (void) k; (void) o; return false; }
size_t   r2u_address(const uint8_t k[32], char* o, size_t c) { (void) k; (void) o; (void) c; return 0; }
int      r2u_contact_capacity(void) { return 0; }
int      r2u_contact_count(void) { return 0; }
int      r2u_contact_add(const char* t, uint8_t k[32]) { (void) t; (void) k; return R2U_CONTACT_FAILED; }
int      r2u_contact_save(const uint8_t k[32]) { (void) k; return R2U_CONTACT_FAILED; }
bool     r2u_contact_forget(const uint8_t k[32]) { (void) k; return false; }
int      r2u_announce(int s) { (void) s; return R2U_ANNOUNCE_FAILED; }
int      r2u_send_direct(const uint8_t k[32], const char* t, size_t l, uint32_t* x) { (void) k; (void) t; (void) l; (void) x; return 0; }
void     r2u_conversation_read(int k, int i, const uint8_t key[32]) { (void) k; (void) i; (void) key; }
int      r2u_batt_percent(void) { return -1; }
bool     r2u_batt_external(void) { return false; }
uint16_t r2u_batt_mv(void) { return 0; }
int      r2u_gps_state(void) { return 0; }
void     r2u_gps_set(bool on) { (void) on; }
bool     r2u_gps_fix(int32_t* a, int32_t* b, int* s) { (void) a; (void) b; (void) s; return false; }
bool     r2u_sound_available(void) { return false; }
void     r2u_sound(int w) { (void) w; }
int      r2u_settings_read(uint8_t* b, int m) { (void) b; (void) m; return 0; }
bool     r2u_settings_write(const uint8_t* b, int l) { (void) b; (void) l; return false; }
void     r2u_reboot(void) {}
bool     r2u_meshcore_info(char* v, size_t c) { (void) v; (void) c; return false; }
bool     r2u_switch_to_meshcore(void) { return false; }
