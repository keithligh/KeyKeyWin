//
// KeyKeyRustFfi.h
// Single Source of Truth for the internal C-ABI declarations exported by `keykey_engine.lib`.
// Included by both `KeyKeyEngine.cpp` and `PhraseBridge.cpp` to guarantee ODR-clean types.
//

#pragma once

#include <cstddef>
#include <cstdint>

struct KkRuntime;
struct KkSession;
struct KkPlist;

extern "C" {

struct KkBytes {
    uint8_t* ptr;
    size_t len;
    size_t cap;
};

void kk_bytes_free(KkBytes buf);
KkBytes kk_sqlite_runtime_version();
KkBytes kk_compose_bopomofo_keys(const uint8_t* layout_ptr, size_t layout_len,
                                 const uint8_t* keys_ptr, size_t keys_len);

KkRuntime* kk_runtime_create(const uint8_t* data_dir_ptr, size_t data_dir_len,
                             const uint8_t* user_dir_ptr, size_t user_dir_len,
                             const uint8_t* locale_ptr, size_t locale_len,
                             KkBytes* out_err);
void kk_runtime_destroy(KkRuntime* rt);
KkBytes kk_runtime_database_version(const KkRuntime* rt);
int32_t kk_runtime_is_mmap_active(const KkRuntime* rt);
uint64_t kk_runtime_unigram_count(const KkRuntime* rt);
uint64_t kk_runtime_bigram_count(const KkRuntime* rt);
// force: 0 = 250ms-throttled poll, 1 = unconditional reload, 2 = unthrottled stat-only timestamp check.
int32_t kk_runtime_check_reload(KkRuntime* rt, int32_t force, int32_t signaled);
KkBytes kk_runtime_get_appearance(const KkRuntime* rt);
KkBytes kk_runtime_available_ims(const KkRuntime* rt);
KkBytes kk_runtime_primary_im(const KkRuntime* rt);
KkBytes kk_runtime_primary_im_localized(const KkRuntime* rt);
int32_t kk_runtime_set_primary_im(KkRuntime* rt, const uint8_t* id_ptr, size_t id_len);
KkBytes kk_runtime_cycle_next_im(KkRuntime* rt);
int32_t kk_runtime_is_sc_enabled(const KkRuntime* rt);
int32_t kk_runtime_toggle_sc(KkRuntime* rt);
int32_t kk_runtime_set_sc_enabled(KkRuntime* rt, int32_t enabled);
KkBytes kk_runtime_active_reverse_lookup(const KkRuntime* rt);
int32_t kk_runtime_set_reverse_lookup(KkRuntime* rt, const uint8_t* id_ptr, size_t id_len);
KkBytes kk_runtime_symbol_categories(const KkRuntime* rt);
KkBytes kk_runtime_convert_output_filters(const KkRuntime* rt, const uint8_t* text_ptr, size_t text_len);

KkSession* kk_session_create();
void kk_session_destroy(KkSession* s);
void kk_session_activate(KkSession* s, KkRuntime* rt);
void kk_session_deactivate(KkSession* s, KkRuntime* rt);
void kk_session_clear(KkSession* s);
int32_t kk_session_is_composing(const KkSession* s);
int32_t kk_session_is_candidate_visible(const KkSession* s);
KkBytes kk_session_residue_text(const KkSession* s, const KkRuntime* rt);
KkBytes kk_session_shift_toggle_raw_text(const KkSession* s, const KkRuntime* rt);
int32_t kk_session_test_key(KkSession* s, KkRuntime* rt, uint32_t key_code, uint32_t mods);
void kk_session_note_passthrough_key(KkSession* s, uint32_t key_code, uint32_t mods);
KkBytes kk_session_dismiss_associated_if_any(KkSession* s, const KkRuntime* rt);
KkBytes kk_session_handle_key(KkSession* s, KkRuntime* rt, uint32_t key_code, uint32_t mods,
                              const uint8_t* direct_ptr, size_t direct_len);
KkBytes kk_session_highlight_candidate(KkSession* s, KkRuntime* rt, size_t global_idx);
KkBytes kk_session_select_candidate(KkSession* s, KkRuntime* rt, size_t page_local_idx);
KkBytes kk_session_change_page(KkSession* s, KkRuntime* rt, int32_t next_page);
KkBytes kk_session_cancel_candidates(KkSession* s, KkRuntime* rt);
KkBytes kk_session_commit_direct(KkSession* s, KkRuntime* rt, const uint8_t* text_ptr, size_t text_len);
KkBytes kk_session_repeat_last_commit(KkSession* s, KkRuntime* rt);
KkBytes kk_session_snapshot(const KkSession* s, const KkRuntime* rt, int32_t handled);

int32_t kk_phrase_get_count(const uint8_t* db_ptr, size_t db_len);
KkBytes kk_phrase_get_row(const uint8_t* db_ptr, size_t db_len, int32_t row_index);
KkBytes kk_phrase_get_all(const uint8_t* db_ptr, size_t db_len);
KkBytes kk_phrase_get_readings_for_char(const uint8_t* sys_db_ptr, size_t sys_db_len,
                                        const uint8_t* ch_ptr, size_t ch_len);
int32_t kk_phrase_add_or_update(const uint8_t* db_ptr, size_t db_len,
                                const uint8_t* phrase_ptr, size_t phrase_len,
                                const uint8_t* reading_ptr, size_t reading_len);
int32_t kk_phrase_delete_row(const uint8_t* db_ptr, size_t db_len, int32_t row_index);
int32_t kk_phrase_delete_phrase(const uint8_t* db_ptr, size_t db_len,
                                const uint8_t* phrase_ptr, size_t phrase_len,
                                const uint8_t* reading_ptr, size_t reading_len);
int32_t kk_phrase_import_file(const uint8_t* db_ptr, size_t db_len,
                              const uint8_t* file_ptr, size_t file_len);
int32_t kk_phrase_export_file(const uint8_t* db_ptr, size_t db_len,
                              const uint8_t* file_ptr, size_t file_len);
int32_t kk_phrase_get_exclusion_count(const uint8_t* db_ptr, size_t db_len);
KkBytes kk_phrase_get_exclusion_row(const uint8_t* db_ptr, size_t db_len, int32_t row_index);
int32_t kk_phrase_add_exclusion(const uint8_t* db_ptr, size_t db_len,
                                const uint8_t* phrase_ptr, size_t phrase_len,
                                const uint8_t* reading_ptr, size_t reading_len);
int32_t kk_phrase_remove_exclusion(const uint8_t* db_ptr, size_t db_len,
                                   const uint8_t* phrase_ptr, size_t phrase_len,
                                   const uint8_t* reading_ptr, size_t reading_len);

KkPlist* kk_plist_open(const uint8_t* path_ptr, size_t path_len, int32_t read_if_exists);
void kk_plist_destroy(KkPlist* p);
void kk_plist_set_string(KkPlist* p, const uint8_t* k_ptr, size_t k_len, const uint8_t* v_ptr, size_t v_len);
KkBytes kk_plist_get_string(const KkPlist* p, const uint8_t* k_ptr, size_t k_len);
int32_t kk_plist_write(KkPlist* p);

} // extern "C"
