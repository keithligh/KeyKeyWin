//! Core 2026 pure-Rust KeyKey IME runtime and per-session state machine.
//!
//! Replaces legacy `OpenVanilla`, `PlainVanilla`, `Manjusri`, `Formosa`, `OVIMMandarin`,
//! `OVIMGeneric`, `OVAF*`, and `OVOF*` with a memory-safe, zero-dependency Rust engine.

use std::collections::{BTreeMap, HashSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

use crate::cantonese::{
    self, CantoneseCandidateChoice, CantoneseScheme, SmartCantoneseComposer,
};
use crate::cin::{CinTable, UiLocale};
use crate::klm::{LexiconStore, ENGLISH_KEY_PREFIX};
use crate::mandarin::{BopomofoReadingBuffer, BopomofoSyllable, KeyboardLayout};
use crate::pinyin::{self, HanyuPinyinComposer, PinyinCandidate};
use crate::plist::{parse_plist_str, PlistFile, PlistValue};
use crate::user_db::{self, UserLearningCache};
use crate::viterbi::{CandidateChoice, SmartMandarinComposer};
use crate::win_ffi;

pub const LOADER_IDENTIFIER: &str = "com.keykeywin.KeyKey";
pub const LOADER_NAME: &str = "KeyKey";
pub const DEFAULT_PRIMARY_INPUT_METHOD: &str = "SmartCantonese";
pub const BLENDED_MIXED_ID: &str = "BlendedMixed";
pub const SIMPLIFIED_FILTER_ID: &str = "ChineseCharacterConvertor-TC2SC";
pub const ASSOC_FILTER_ID: &str = "AssociatedPhrase";
pub const BOPOMOFO_CORRECTION_FILTER_ID: &str = "BopomofoCorrection";

// Key codes matching OVKeyCode for 100% API compatibility.
pub const KEY_HOME: u32 = 1;
pub const KEY_END: u32 = 4;
pub const KEY_BACKSPACE: u32 = 8;
pub const KEY_TAB: u32 = 9;
pub const KEY_PAGE_UP: u32 = 11;
pub const KEY_PAGE_DOWN: u32 = 12;
pub const KEY_RETURN: u32 = 13;
pub const KEY_ESC: u32 = 27;
pub const KEY_LEFT: u32 = 28;
pub const KEY_RIGHT: u32 = 29;
pub const KEY_UP: u32 = 30;
pub const KEY_DOWN: u32 = 31;
pub const KEY_SPACE: u32 = 32;
pub const KEY_DELETE: u32 = 127;

// Modifier masks matching OVKeyMask.
pub const MOD_ALT: u32 = 0x0001;
pub const MOD_OPT: u32 = 0x0002;
pub const MOD_CTRL: u32 = 0x0004;
pub const MOD_SHIFT: u32 = 0x0008;
pub const MOD_NUMLOCK: u32 = 0x0020;
pub const MOD_CAPSLOCK: u32 = 0x0040;
pub const MOD_DIRECT_TEXT: u32 = 0x0080;

const CONFIG_POLL_INTERVAL_MS: u64 = 250;

#[derive(Debug, Clone)]
pub struct AppearanceSettings {
    pub horizontal_candidate_panel: bool,
    pub theme_mode: String,
    pub candidate_font_size: i32,
    pub show_notify_window: bool,
    pub ignore_shift_toggle: bool,
    pub commit_raw_ascii_on_shift_toggle: bool,
    pub toggle_full_width_with_shift_space: bool,
    pub caps_lock_alphanumeric: bool,
    pub initial_input_mode: String,
    pub chinese_converter_toggle_key: String,
    pub ui_language: String,
    pub toggle_im_with_ctrl_backslash: bool,
    pub repeat_last_commit_text_key: String,
    pub one_key_trigger: String,
    pub play_sound_on_typing_error: bool,
    pub show_floating_bar: bool,
    pub floating_bar_mini_mode: bool,
    pub floating_bar_pos_x: i32,
    pub floating_bar_pos_y: i32,
    pub transparent_status_bar: bool,
    pub use_floating_input_buffer: bool,
    pub keyboard_follow_cursor: bool,
    pub highlight_color: String,
    pub background_color: String,
    pub text_color: String,
    pub last_symbol_table_page: i32,
}

impl Default for AppearanceSettings {
    fn default() -> Self {
        Self {
            horizontal_candidate_panel: false,
            theme_mode: "Auto".to_string(),
            candidate_font_size: 14,
            show_notify_window: false,
            ignore_shift_toggle: true,
            commit_raw_ascii_on_shift_toggle: false,
            toggle_full_width_with_shift_space: false,
            caps_lock_alphanumeric: false,
            initial_input_mode: "Chinese".to_string(),
            chinese_converter_toggle_key: String::new(),
            ui_language: "zh_HK".to_string(),
            toggle_im_with_ctrl_backslash: true,
            repeat_last_commit_text_key: String::new(),
            one_key_trigger: String::new(),
            play_sound_on_typing_error: true,
            show_floating_bar: true,
            floating_bar_mini_mode: false,
            floating_bar_pos_x: -1,
            floating_bar_pos_y: -1,
            transparent_status_bar: false,
            use_floating_input_buffer: false,
            keyboard_follow_cursor: true,
            highlight_color: String::new(),
            background_color: String::new(),
            text_color: String::new(),
            last_symbol_table_page: 0,
        }
    }
}

#[derive(Debug, Clone)]
pub struct InputMethodInfo {
    pub identifier: String,
    pub localized_name: String,
    pub suppressed: bool,
}

#[derive(Debug, Clone)]
pub struct SymbolCategory {
    pub name: String,
    pub items: Vec<String>,
    pub labels: Vec<String>,
    pub is_button_list: bool,
}

#[derive(Debug, Clone, Default)]
pub struct StepSnapshot {
    pub handled: bool,
    pub state_changed: bool,
    pub beep: bool,
    pub committed_text: String,
    pub composing_text: String,
    pub cursor_index_utf16: usize,
    pub solid_highlight_ranges: Vec<(usize, usize)>,
    pub candidate_visible: bool,
    pub candidate_horizontal: bool,
    pub candidates: Vec<String>,
    pub all_candidates: Vec<String>,
    pub selection_keys: Vec<char>,
    pub highlighted_candidate_index: usize,
    pub current_page: usize,
    pub page_count: usize,
    pub candidates_per_page: usize,
    pub tool_tip_text: String,
    pub reading_range_utf16: (usize, usize),
    pub candidate_in_control: bool,
    pub candidate_header: String,
    pub candidate_annotations: Vec<String>,
}

#[derive(Debug, Clone)]
struct SmartCantoneseConfig {
    scheme: CantoneseScheme,
    fuzzy_lazy_sounds: bool,
    enable_phonological_abbreviations: bool,
    enable_mixed_phonological_abbreviations: bool,
    selection_keys: Vec<char>,
    buffer_size: usize,
    show_candidate_list_with_space: bool,
    clear_composing_text_with_esc: bool,
    move_cursor_after_selection: bool,
    cursor_at_end_of_target_block: bool,
    use_space_as_first_candidate: bool,
    shift_key_always_commit_uppercase: bool,
    use_dynamic_frequency: bool,
    allow_numeric_tone_input: bool,
    show_cantonese_pronunciation: bool,
    use_override_table: String,
}

impl Default for SmartCantoneseConfig {
    fn default() -> Self {
        Self {
            scheme: CantoneseScheme::NewYale,
            fuzzy_lazy_sounds: true,
            enable_phonological_abbreviations: true,
            enable_mixed_phonological_abbreviations: true,
            selection_keys: "1234567890".chars().collect(),
            buffer_size: 15,
            show_candidate_list_with_space: false,
            clear_composing_text_with_esc: true,
            move_cursor_after_selection: true,
            cursor_at_end_of_target_block: false,
            use_space_as_first_candidate: false,
            shift_key_always_commit_uppercase: true,
            use_dynamic_frequency: true,
            allow_numeric_tone_input: false,
            show_cantonese_pronunciation: false,
            use_override_table: String::new(),
        }
    }
}

#[derive(Debug, Clone)]
struct SmartMandarinConfig {
    layout: KeyboardLayout,
    selection_keys: Vec<char>,
    buffer_size: usize,
    show_candidate_list_with_space: bool,
    clear_composing_text_with_esc: bool,
    move_cursor_after_selection: bool,
    cursor_at_end_of_target_block: bool,
    use_space_as_first_candidate: bool,
    shift_key_always_commit_uppercase: bool,
}

impl Default for SmartMandarinConfig {
    fn default() -> Self {
        Self {
            layout: KeyboardLayout::Standard,
            selection_keys: "123456789".chars().collect(),
            buffer_size: 15,
            show_candidate_list_with_space: false,
            clear_composing_text_with_esc: true,
            move_cursor_after_selection: true,
            cursor_at_end_of_target_block: false,
            use_space_as_first_candidate: false,
            shift_key_always_commit_uppercase: false,
        }
    }
}

#[derive(Debug, Clone)]
struct TraditionalMandarinConfig {
    layout: KeyboardLayout,
    selection_keys: Vec<char>,
    use_encoding: String,
}

impl Default for TraditionalMandarinConfig {
    fn default() -> Self {
        Self {
            layout: KeyboardLayout::Standard,
            selection_keys: "123456789".chars().collect(),
            use_encoding: String::new(),
        }
    }
}

#[derive(Debug, Clone)]
struct HanyuPinyinConfig {
    selection_keys: Vec<char>,
    allow_numeric_tone_input: bool,
    use_dynamic_frequency: bool,
    use_override_table: String,
    use_encoding: String,
    use_space_as_first_candidate: bool,
    clear_composing_text_with_esc: bool,
    shift_key_always_commit_uppercase: bool,
}

impl Default for HanyuPinyinConfig {
    fn default() -> Self {
        Self {
            selection_keys: "123456789".chars().collect(),
            allow_numeric_tone_input: false,
            use_dynamic_frequency: true,
            use_override_table: String::new(),
            use_encoding: String::new(),
            use_space_as_first_candidate: false,
            clear_composing_text_with_esc: true,
            shift_key_always_commit_uppercase: true,
        }
    }
}

#[derive(Debug, Clone)]
struct BlendedMixedConfig {
    cangjie_generation: String, // "3" (default) or "5"
    use_encoding: String,       // "BIG5-HKSCS" (default)
    use_dynamic_frequency: bool,
    use_space_as_first_candidate: bool,
    clear_composing_text_with_esc: bool,
    shift_key_always_commit_uppercase: bool,
    selection_keys: Vec<char>,
}

impl Default for BlendedMixedConfig {
    fn default() -> Self {
        Self {
            cangjie_generation: "3".to_string(),
            use_encoding: "BIG5-HKSCS".to_string(),
            use_dynamic_frequency: true,
            use_space_as_first_candidate: false,
            clear_composing_text_with_esc: true,
            shift_key_always_commit_uppercase: true,
            selection_keys: "123456789".chars().collect(),
        }
    }
}

impl BlendedMixedConfig {
    fn cangjie_module_id(&self) -> &'static str {
        if self.cangjie_generation.trim() == "5" {
            "Generic-cj5-hk-cin"
        } else {
            "Generic-cj-cin"
        }
    }

    fn secondary_cangjie_module_id(&self) -> &'static str {
        if self.cangjie_generation.trim() == "5" {
            "Generic-cj-cin"
        } else {
            "Generic-cj5-hk-cin"
        }
    }
}

#[derive(Debug, Clone)]
struct GenericImConfig {
    compose_while_typing: bool,
    clear_reading_on_error: bool,
    should_commit_at_max_radical_length: bool,
    use_dynamic_frequency: bool,
    match_one_char: Option<char>,
    match_zero_or_more_char: Option<char>,
    max_radical_length: usize,
    use_space_as_first_candidate: bool,
    send_first_with_space_one_page: bool,
    use_override_table: String,
    use_encoding: String,
    use_numpad_stroke_keys: bool,
    use_uiojkl_stroke_keys: bool,
    shift_key_always_commit_uppercase: bool,
}

pub fn is_builtin_cangjie_or_quick_module(module_id: &str) -> bool {
    module_id.eq_ignore_ascii_case("Generic-cj-cin")
        || module_id.eq_ignore_ascii_case("Generic-simplex-cin")
        || module_id.eq_ignore_ascii_case("Generic-cj5-hk-cin")
        || module_id.eq_ignore_ascii_case("Generic-simplex5-hk-cin")
}

impl GenericImConfig {
    fn defaults_for(module_id: &str) -> Self {
        let lower = module_id.to_ascii_lowercase();
        let default_encoding = if is_builtin_cangjie_or_quick_module(module_id) {
            "BIG5-HKSCS".to_string()
        } else {
            String::new()
        };
        if lower == "generic-relaxhk-cin" {
            // Keith Li's personal RelaxHK Cantonese (鬆馳耶魯): live auto-compose + dynamic usage-frequency.
            Self {
                compose_while_typing: true,
                clear_reading_on_error: false,
                should_commit_at_max_radical_length: false,
                use_dynamic_frequency: true,
                match_one_char: Some('?'),
                match_zero_or_more_char: Some('*'),
                max_radical_length: 20,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: false,
                use_override_table: String::new(),
                use_encoding: String::new(),
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        } else if lower == "generic-newyale-cin" {
            // Multi-habit Hong Kong Cantonese table (新耶魯 / NewYale): live auto-compose + dynamic usage-frequency.
            Self {
                compose_while_typing: true,
                clear_reading_on_error: false,
                should_commit_at_max_radical_length: false,
                use_dynamic_frequency: true,
                match_one_char: Some('?'),
                match_zero_or_more_char: Some('*'),
                max_radical_length: 12,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: false,
                use_override_table: String::new(),
                use_encoding: String::new(),
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        } else if lower == "generic-simplex5-hk-cin" {
            // Hong Kong Quick 5 (速成五代): 2-key head+tail with default frequency learning.
            Self {
                compose_while_typing: false,
                clear_reading_on_error: true,
                should_commit_at_max_radical_length: true,
                use_dynamic_frequency: true,
                match_one_char: None,
                match_zero_or_more_char: None,
                max_radical_length: 2,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: false,
                use_override_table: String::new(),
                use_encoding: default_encoding,
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        } else if lower == "generic-stroke5-cin" {
            // Hong Kong 5-Stroke (五筆畫): hspnz + wsadz + macOS jkluio (or opt-in G6/T5 uiojkl), live prefix compose + frequency.
            Self {
                compose_while_typing: true,
                clear_reading_on_error: false,
                should_commit_at_max_radical_length: false,
                use_dynamic_frequency: true,
                match_one_char: Some('?'),
                match_zero_or_more_char: Some('*'),
                max_radical_length: 24,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: false,
                use_override_table: String::new(),
                use_encoding: String::new(),
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        } else if lower.contains("cj") && lower.ends_with("cin") {
            Self {
                compose_while_typing: false,
                clear_reading_on_error: true,
                should_commit_at_max_radical_length: false,
                use_dynamic_frequency: false,
                match_one_char: Some('?'),
                match_zero_or_more_char: Some('*'),
                max_radical_length: 5,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: true,
                use_override_table: String::new(),
                use_encoding: default_encoding,
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        } else if lower.contains("simplex") && lower.ends_with("cin") {
            Self {
                compose_while_typing: false,
                clear_reading_on_error: true,
                should_commit_at_max_radical_length: true,
                use_dynamic_frequency: false,
                match_one_char: None,
                match_zero_or_more_char: None,
                max_radical_length: 2,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: false,
                use_override_table: String::new(),
                use_encoding: default_encoding,
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        } else {
            // Custom Generic .cin tables default to ComposeWhileTyping=false (matching OVIMGeneric.cpp:715);
            // `%auto_compose true` in the `.cin` header or per-module plist overrides enable live compose.
            Self {
                compose_while_typing: false,
                clear_reading_on_error: false,
                should_commit_at_max_radical_length: false,
                use_dynamic_frequency: true,
                match_one_char: Some('?'),
                match_zero_or_more_char: Some('*'),
                max_radical_length: 20,
                use_space_as_first_candidate: false,
                send_first_with_space_one_page: false,
                use_override_table: String::new(),
                use_encoding: String::new(),
                use_numpad_stroke_keys: false,
                use_uiojkl_stroke_keys: false,
                shift_key_always_commit_uppercase: false,
            }
        }
    }
}

pub const CUSTOM_ASSOC_FILENAME: &str = "CustomAssociatedPhrases.txt";
pub const ASSOC_MAX_TAILS_PER_HEAD: usize = 72;
const MAX_CUSTOM_ASSOC_BYTES: usize = 4 * 1024 * 1024;
pub const CUSTOM_ENGLISH_FILENAME: &str = "CustomEnglishTranslation.txt";
pub const ENGLISH_MAX_CANDS_PER_KEY: usize = 36;
const MAX_CUSTOM_ENGLISH_BYTES: usize = 4 * 1024 * 1024;
const BLENDED_MAX_KEY_LEN: usize = 24;
const BLENDED_TOKEN_MAX_LEN: usize = 64;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum AssociatedPhraseMode {
    Cantonese,
    Written,
}

impl AssociatedPhraseMode {
    pub fn from_plist_str(raw: &str) -> Self {
        if raw.trim().eq_ignore_ascii_case("Written") {
            Self::Written
        } else {
            Self::Cantonese
        }
    }

    pub fn as_plist_str(self) -> &'static str {
        match self {
            Self::Cantonese => "Cantonese",
            Self::Written => "Written",
        }
    }
}

pub fn parse_custom_associated_phrases_bytes(
    bytes: &[u8],
) -> Result<BTreeMap<String, Vec<String>>, String> {
    if bytes.is_empty() {
        return Err("empty custom associated-phrase file".to_string());
    }
    if bytes.len() > MAX_CUSTOM_ASSOC_BYTES {
        return Err("custom associated-phrase file exceeds 4 MiB limit".to_string());
    }
    let decoded = CinTable::decode_cin_bytes(bytes)?;
    if decoded.contains('\0') {
        return Err("binary NUL character in custom associated-phrase file".to_string());
    }
    Ok(parse_custom_associated_phrases_str(&decoded))
}

pub fn parse_custom_associated_phrases_str(content: &str) -> BTreeMap<String, Vec<String>> {
    let mut map: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let is_trim_ws = |c: char| c.is_whitespace() || c == '\u{3000}';
    let is_head_delim = |c: char| {
        matches!(
            c,
            ' ' | '\t' | '\u{3000}' | '=' | ':' | '：' | ',' | '，' | '、'
        )
    };
    let is_tail_sep = |c: char| {
        matches!(c, ',' | '，' | '、' | '\t' | ' ' | '\u{3000}')
    };

    for (idx, raw_line) in content.lines().enumerate() {
        let mut line = raw_line;
        if idx == 0 {
            line = line.trim_start_matches('\u{FEFF}');
        }
        let trimmed = line.trim_matches(is_trim_ws);
        if trimmed.is_empty()
            || trimmed.starts_with('#')
            || trimmed.starts_with(';')
            || trimmed.starts_with("//")
        {
            continue;
        }
        let mut chars = trimmed.chars();
        let Some(head_ch) = chars.next() else {
            continue;
        };
        if head_ch.is_control() || is_trim_ws(head_ch) {
            continue;
        }
        let after_head = &trimmed[head_ch.len_utf8()..];
        if after_head.is_empty() {
            continue;
        }
        let head_key = head_ch.to_string();
        if after_head.starts_with(is_head_delim) {
            let rest = after_head.trim_start_matches(is_head_delim);
            if rest.is_empty() {
                continue;
            }
            let entry = map.entry(head_key).or_default();
            for token in rest.split(is_tail_sep) {
                if token.is_empty()
                    || token.chars().count() > 16
                    || token.chars().any(|c| c.is_control())
                {
                    continue;
                }
                if entry.len() < ASSOC_MAX_TAILS_PER_HEAD && !entry.iter().any(|x| x == token) {
                    entry.push(token.to_string());
                }
            }
        } else {
            if after_head.chars().count() > 16
                || after_head
                    .chars()
                    .any(|c| c.is_control() || is_trim_ws(c) || is_tail_sep(c))
            {
                continue;
            }
            let entry = map.entry(head_key).or_default();
            if entry.len() < ASSOC_MAX_TAILS_PER_HEAD && !entry.iter().any(|x| x == after_head) {
                entry.push(after_head.to_string());
            }
        }
    }
    map.retain(|_, v| !v.is_empty());
    map
}

pub fn parse_custom_english_translation_bytes(
    bytes: &[u8],
) -> Result<BTreeMap<String, Vec<String>>, String> {
    if bytes.is_empty() {
        return Err("empty custom English translation file".to_string());
    }
    if bytes.len() > MAX_CUSTOM_ENGLISH_BYTES {
        return Err("custom English translation file exceeds 4 MiB limit".to_string());
    }
    let decoded = CinTable::decode_cin_bytes(bytes)?;
    if decoded.contains('\0') {
        return Err("binary NUL character in custom English translation file".to_string());
    }
    Ok(parse_custom_english_translation_str(&decoded))
}

pub fn parse_custom_english_translation_str(content: &str) -> BTreeMap<String, Vec<String>> {
    let mut map: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let is_trim_ws = |c: char| c.is_whitespace() || c == '\u{3000}';
    let is_key_delim = |c: char| matches!(c, '\t' | ' ' | '\u{3000}' | '=' | ':' | '：');
    let is_val_sep = |c: char| matches!(c, ',' | '，' | '、' | ';' | '；' | '\t' | ' ' | '\u{3000}');

    for (idx, raw_line) in content.lines().enumerate() {
        let mut line = raw_line;
        if idx == 0 {
            line = line.trim_start_matches('\u{FEFF}');
        }
        let trimmed = line.trim_matches(is_trim_ws);
        if trimmed.is_empty()
            || trimmed.starts_with('#')
            || trimmed.starts_with(';')
            || trimmed.starts_with("//")
        {
            continue;
        }
        let Some(delim_pos) = trimmed.find(is_key_delim) else {
            continue;
        };
        let key_en = trimmed[..delim_pos].trim().to_ascii_lowercase();
        if key_en.is_empty()
            || key_en.len() > BLENDED_MAX_KEY_LEN
            || !key_en.bytes().all(|b| b.is_ascii_lowercase())
        {
            continue;
        }
        let rest = trimmed[delim_pos..].trim_start_matches(is_key_delim);
        if rest.is_empty() {
            continue;
        }
        let entry = map.entry(key_en).or_default();
        for token in rest.split(is_val_sep) {
            let tok = token.trim();
            if tok.is_empty()
                || tok.chars().count() > 24
                || tok.chars().any(|c| c.is_control())
            {
                continue;
            }
            if entry.len() < ENGLISH_MAX_CANDS_PER_KEY && !entry.iter().any(|x| x == tok) {
                entry.push(tok.to_string());
            }
        }
    }
    map.retain(|_, v| !v.is_empty());
    map
}

enum CustomAssocFileLoad {
    Loaded(BTreeMap<String, Vec<String>>),
    Missing,
    TransientReadError,
}

pub struct EngineRuntime {
    data_dir: PathBuf,
    user_dir: PathBuf,
    startup_locale: String,
    locale: String,
    lexicon: Arc<LexiconStore>,
    loader_plist: PlistFile,
    module_plists: BTreeMap<String, PlistFile>,
    user_cins: BTreeMap<String, Arc<CinTable>>,
    user_cin_stamps: BTreeMap<PathBuf, (u64, u64)>,
    user_cache: UserLearningCache,
    appearance: AppearanceSettings,
    symbol_categories: Mutex<Option<Vec<SymbolCategory>>>,
    user_canned_stamp: Option<(u64, u64)>,
    user_canned_txt_stamp: Option<(u64, u64)>,
    custom_assoc_stamp: Option<(u64, u64)>,
    custom_assoc_retry_pending: bool,
    custom_assoc: BTreeMap<String, Vec<String>>,
    custom_english_stamp: Option<(u64, u64)>,
    custom_english_retry_pending: bool,
    custom_english: BTreeMap<String, Vec<String>>,
    last_reload_check_tick: u64,
    last_tracked_module_id: String,
    in_memory_primary_fallback: Option<String>,
}

impl EngineRuntime {
    pub fn initialize(
        data_dir: PathBuf,
        user_dir: PathBuf,
        locale: String,
    ) -> Result<Self, String> {
        let _ = fs::create_dir_all(&user_dir);
        let _ = fs::create_dir_all(user_dir.join("DataTables").join("Generic"));
        let _ = fs::create_dir_all(user_dir.join("OVIMMandarinPackage"));

        let db_dir = data_dir.join("Databases");
        let klm_path = db_dir.join("KeyKeyLexicon.klm");
        let sqlite_path = db_dir.join("KeyKey.db");

        let lexicon = if klm_path.is_file() {
            match LexiconStore::open_mmap_shared(&klm_path) {
                Ok(store) => store,
                Err(klm_err) => {
                    if sqlite_path.is_file() {
                        Arc::new(LexiconStore::load_from_sqlite_readonly(&sqlite_path).map_err(|db_err| {
                            format!("KLM open failed ({klm_err}) and KeyKey.db fallback failed ({db_err})")
                        })?)
                    } else {
                        return Err(format!("KeyKeyLexicon.klm failed ({klm_err}) and KeyKey.db missing"));
                    }
                }
            }
        } else if sqlite_path.is_file() {
            Arc::new(LexiconStore::load_from_sqlite_readonly(&sqlite_path)?)
        } else {
            return Err(format!(
                "Neither KeyKeyLexicon.klm nor KeyKey.db found in {}",
                db_dir.display()
            ));
        };

        let loader_plist_path = user_dir.join(format!("{LOADER_IDENTIFIER}.plist"));
        let mut loader_plist = PlistFile::open_or_new(loader_plist_path, true);
        if !loader_plist.load_failed_on_existing()
            && loader_plist
                .root()
                .get_str("PrimaryInputMethod")
                .unwrap_or("")
                .is_empty()
        {
            loader_plist
                .root_mut()
                .set_string("PrimaryInputMethod", DEFAULT_PRIMARY_INPUT_METHOD);
            let _ = loader_plist.write();
        }

        let user_phrase_db = user_dir
            .join("OVIMMandarinPackage")
            .join("SmartMandarinUserData.db");
        let user_cache = user_db::load_user_cache(&user_phrase_db, 200).unwrap_or_default();

        let user_canned_stamp = win_ffi::file_write_stamp(&user_dir.join("UserCannedMessages.plist"));
        let user_canned_txt_stamp =
            win_ffi::file_write_stamp(&user_dir.join("UserCannedMessages.txt"));
        let custom_assoc_path = user_dir.join(CUSTOM_ASSOC_FILENAME);
        let raw_custom_assoc_stamp = win_ffi::file_write_stamp(&custom_assoc_path);
        let (custom_assoc_stamp, custom_assoc, custom_assoc_retry_pending) =
            match Self::load_custom_associated_phrases_file(&custom_assoc_path) {
                CustomAssocFileLoad::Loaded(map) => (raw_custom_assoc_stamp, map, false),
                CustomAssocFileLoad::Missing => (None, BTreeMap::new(), false),
                CustomAssocFileLoad::TransientReadError => (None, BTreeMap::new(), true),
            };
        let custom_english_path = user_dir.join(CUSTOM_ENGLISH_FILENAME);
        let raw_custom_english_stamp = win_ffi::file_write_stamp(&custom_english_path);
        let (custom_english_stamp, custom_english, custom_english_retry_pending) =
            match Self::load_custom_english_translation_file(&custom_english_path) {
                CustomAssocFileLoad::Loaded(map) => (raw_custom_english_stamp, map, false),
                CustomAssocFileLoad::Missing => (None, BTreeMap::new(), false),
                CustomAssocFileLoad::TransientReadError => (None, BTreeMap::new(), true),
            };

        let mut rt = Self {
            data_dir,
            user_dir,
            startup_locale: locale.clone(),
            locale,
            lexicon,
            loader_plist,
            module_plists: BTreeMap::new(),
            user_cins: BTreeMap::new(),
            user_cin_stamps: BTreeMap::new(),
            user_cache,
            appearance: AppearanceSettings::default(),
            symbol_categories: Mutex::new(None),
            user_canned_stamp,
            user_canned_txt_stamp,
            custom_assoc_stamp,
            custom_assoc_retry_pending,
            custom_assoc,
            custom_english_stamp,
            custom_english_retry_pending,
            custom_english,
            last_reload_check_tick: 0,
            last_tracked_module_id: String::new(),
            in_memory_primary_fallback: None,
        };

        let _ = rt.scan_user_cins(true);
        rt.reconcile_primary_input_method();
        rt.refresh_appearance_settings();
        rt.last_tracked_module_id = rt.primary_input_method();
        let active_im = rt.last_tracked_module_id.clone();
        rt.ensure_module_plist_loaded(&active_im);
        // Preload SmartCantonese settings so OneKey metadata ordering honors persisted
        // RomanizationScheme (e.g. Jyutping) even before SmartCantonese is first selected.
        rt.ensure_module_plist_loaded("SmartCantonese");
        Ok(rt)
    }

    pub fn data_dir(&self) -> &Path {
        &self.data_dir
    }

    pub fn user_dir(&self) -> &Path {
        &self.user_dir
    }

    pub fn user_phrase_db_path(&self) -> PathBuf {
        self.user_dir
            .join("OVIMMandarinPackage")
            .join("SmartMandarinUserData.db")
    }

    pub fn locale(&self) -> &str {
        &self.locale
    }

    pub fn database_version(&self) -> &str {
        self.lexicon.version()
    }

    pub fn is_mmap_active(&self) -> bool {
        self.lexicon.is_mmap_active()
    }

    pub fn unigram_count(&self) -> usize {
        self.lexicon.unigram_count()
    }

    pub fn bigram_count(&self) -> usize {
        self.lexicon.bigram_count()
    }

    pub fn appearance_settings(&self) -> &AppearanceSettings {
        &self.appearance
    }

    pub fn symbol_categories(&self) -> Vec<SymbolCategory> {
        let mut guard = self
            .symbol_categories
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        if let Some(ref cats) = *guard {
            return cats.clone();
        }
        let built = self.build_symbol_categories();
        *guard = Some(built.clone());
        built
    }

    pub fn primary_input_method(&self) -> String {
        if let Some(ref fb) = self.in_memory_primary_fallback {
            if !fb.is_empty() {
                return fb.clone();
            }
        }
        let p = self
            .loader_plist
            .root()
            .get_str("PrimaryInputMethod")
            .unwrap_or("");
        if p.is_empty() {
            DEFAULT_PRIMARY_INPUT_METHOD.to_string()
        } else {
            p.to_string()
        }
    }

    pub fn available_input_methods(&self) -> Vec<InputMethodInfo> {
        let root = self.loader_plist.root();
        let has_suppressed_key = root.get("ModulesSuppressedFromUI").is_some();
        let mut suppressed: HashSet<String> = root
            .get_string_array("ModulesSuppressedFromUI")
            .into_iter()
            .collect();
        if !has_suppressed_key {
            let persisted_primary = root
                .get_str("PrimaryInputMethod")
                .filter(|s| !s.is_empty())
                .unwrap_or(DEFAULT_PRIMARY_INPUT_METHOD);
            if !persisted_primary.eq_ignore_ascii_case("Generic-NewYale-cin") {
                suppressed.insert("Generic-NewYale-cin".to_string());
            }
        }

        let mut list = Vec::new();
        let loc = self.locale.as_str();
        let push_im = |list: &mut Vec<InputMethodInfo>, id: &str, name: String| {
            let is_sup = suppressed.contains(id)
                || (id == "TraditionalMandarin" && suppressed.contains("TraditionalMandarins"));
            list.push(InputMethodInfo {
                identifier: id.to_string(),
                localized_name: name,
                suppressed: is_sup,
            });
        };

        let ui_loc = UiLocale::from_tag(loc);
        let canto_name = ui_loc
            .pick("智慧粵語", "智慧粤语", "Smart Cantonese")
            .to_string();
        push_im(&mut list, "SmartCantonese", canto_name);

        let blended_name = ui_loc
            .pick(
                "混合輸入（倉頡＋粵語＋英譯）",
                "混合输入（仓颉＋粤语＋英译）",
                "Mixed (Cangjie + Cantonese + EN)",
            )
            .to_string();
        push_im(&mut list, BLENDED_MIXED_ID, blended_name);

        if self
            .cin_localized_name_without_decode("Generic-NewYale-cin", loc)
            .is_some()
        {
            let ny_name = ui_loc
                .pick(
                    "新耶魯（單字碼表）",
                    "新耶鲁（单字码表）",
                    "NewYale (Single-Char Table)",
                )
                .to_string();
            push_im(&mut list, "Generic-NewYale-cin", ny_name);
        }

        if let Some(rhk_name) = self.cin_localized_name_without_decode("Generic-Relaxhk-cin", loc) {
            push_im(&mut list, "Generic-Relaxhk-cin", rhk_name);
        }

        if let Some(sx_name) = self.cin_localized_name_without_decode("Generic-simplex-cin", loc) {
            push_im(&mut list, "Generic-simplex-cin", sx_name);
        }

        if let Some(cj_name) = self.cin_localized_name_without_decode("Generic-cj-cin", loc) {
            push_im(&mut list, "Generic-cj-cin", cj_name);
        }

        if let Some(q5_name) = self.cin_localized_name_without_decode("Generic-simplex5-hk-cin", loc) {
            push_im(&mut list, "Generic-simplex5-hk-cin", q5_name);
        }

        if let Some(cj5_name) = self.cin_localized_name_without_decode("Generic-cj5-hk-cin", loc) {
            push_im(&mut list, "Generic-cj5-hk-cin", cj5_name);
        }

        if let Some(st5_name) = self.cin_localized_name_without_decode("Generic-stroke5-cin", loc) {
            push_im(&mut list, "Generic-stroke5-cin", st5_name);
        }

        let pinyin_name = ui_loc
            .pick("漢語拼音", "汉语拼音", "Hanyu Pinyin")
            .to_string();
        push_im(&mut list, "HanyuPinyin", pinyin_name);

        let smart_name = ui_loc
            .pick("好打注音", "好打注音", "Smart Phonetic")
            .to_string();
        push_im(&mut list, "SmartMandarin", smart_name);

        let trad_name = ui_loc
            .pick("傳統注音", "传统注音", "Traditional Phonetic")
            .to_string();
        push_im(&mut list, "TraditionalMandarin", trad_name);

        for (id, tbl) in &self.user_cins {
            if !list.iter().any(|x| x.identifier == *id) {
                push_im(&mut list, id, tbl.localized_name(loc));
            }
        }

        list
    }

    pub fn primary_input_method_localized_name(&self) -> String {
        let primary = self.primary_input_method();
        for im in self.available_input_methods() {
            if im.identifier == primary {
                return im.localized_name;
            }
        }
        primary
    }

    pub fn set_primary_input_method(&mut self, identifier: &str) -> bool {
        if identifier.is_empty() {
            return false;
        }
        let all = self.available_input_methods();
        let canonical = all
            .iter()
            .find(|im| im.identifier == identifier)
            .or_else(|| {
                all.iter()
                    .find(|im| im.identifier.eq_ignore_ascii_case(identifier))
            })
            .map(|im| im.identifier.clone());
        let Some(canonical_id) = canonical else {
            return false;
        };
        let prev = self.primary_input_method();
        self.loader_plist
            .root_mut()
            .set_string("PrimaryInputMethod", &canonical_id);
        if !self.loader_plist.write() {
            self.loader_plist
                .root_mut()
                .set_string("PrimaryInputMethod", prev);
            return false;
        }
        self.in_memory_primary_fallback = None;
        self.ensure_module_plist_loaded(&canonical_id);
        self.last_tracked_module_id = canonical_id;
        true
    }

    pub fn cycle_next_input_method(&mut self) -> String {
        let all = self.available_input_methods();
        let mut enabled: Vec<String> = all
            .iter()
            .filter(|im| !im.suppressed)
            .map(|im| im.identifier.clone())
            .collect();
        if enabled.is_empty() {
            enabled = all.into_iter().map(|im| im.identifier).collect();
        }
        if enabled.is_empty() {
            return String::new();
        }
        let current = self.primary_input_method();
        let next_idx = enabled
            .iter()
            .position(|id| id == &current)
            .map(|i| (i + 1) % enabled.len())
            .unwrap_or(0);
        let next = enabled[next_idx].clone();
        let _ = self.set_primary_input_method(&next);
        next
    }

    pub fn is_simplified_chinese_enabled(&self) -> bool {
        self.loader_plist
            .root()
            .get_string_array("ActivatedOutputFilters")
            .iter()
            .any(|x| x == SIMPLIFIED_FILTER_ID)
    }

    pub fn set_simplified_chinese_enabled(&mut self, enabled: bool) -> bool {
        let mut filters = self
            .loader_plist
            .root()
            .get_string_array("ActivatedOutputFilters");
        let currently = filters.iter().any(|x| x == SIMPLIFIED_FILTER_ID);
        if currently != enabled {
            if enabled {
                filters.push(SIMPLIFIED_FILTER_ID.to_string());
            } else {
                filters.retain(|x| x != SIMPLIFIED_FILTER_ID);
            }
            self.loader_plist
                .root_mut()
                .set_string_array("ActivatedOutputFilters", filters);
            let _ = self.loader_plist.write();
        }
        self.is_simplified_chinese_enabled()
    }

    pub fn toggle_simplified_chinese(&mut self) -> bool {
        let next = !self.is_simplified_chinese_enabled();
        self.set_simplified_chinese_enabled(next)
    }

    pub fn active_reverse_lookup(&self) -> String {
        for af in self
            .loader_plist
            .root()
            .get_string_array("ActivatedAroundFilters")
        {
            if af.starts_with("ReverseLookup-") {
                return af;
            }
        }
        String::new()
    }

    pub fn set_reverse_lookup(&mut self, identifier: &str) -> bool {
        let mut filters = self
            .loader_plist
            .root()
            .get_string_array("ActivatedAroundFilters");
        filters.retain(|x| !x.starts_with("ReverseLookup-"));
        if !identifier.is_empty() {
            filters.push(identifier.to_string());
        }
        self.loader_plist
            .root_mut()
            .set_string_array("ActivatedAroundFilters", filters);
        if !self.loader_plist.write() {
            return false;
        }
        self.active_reverse_lookup() == identifier
    }

    pub fn is_around_filter_activated(&self, filter_id: &str) -> bool {
        self.loader_plist
            .root()
            .get_string_array("ActivatedAroundFilters")
            .iter()
            .any(|x| x == filter_id)
    }

    pub fn associated_phrase_mode(&self) -> AssociatedPhraseMode {
        AssociatedPhraseMode::from_plist_str(
            self.loader_plist
                .root()
                .get_str("AssociatedPhraseMode")
                .unwrap_or("Cantonese"),
        )
    }

    pub fn associated_phrase_space_pages(&self) -> bool {
        self.loader_plist
            .root()
            .get_bool("AssociatedPhraseSpacePages", false)
    }

    fn load_custom_associated_phrases_file(path: &Path) -> CustomAssocFileLoad {
        let meta = match fs::metadata(path) {
            Ok(m) => m,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                return CustomAssocFileLoad::Missing;
            }
            Err(_) => {
                return CustomAssocFileLoad::TransientReadError;
            }
        };
        if !meta.is_file() || meta.len() == 0 || meta.len() > MAX_CUSTOM_ASSOC_BYTES as u64 {
            return CustomAssocFileLoad::Loaded(BTreeMap::new());
        }
        let bytes = match fs::read(path) {
            Ok(b) => b,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                return CustomAssocFileLoad::Missing;
            }
            Err(_) => {
                return CustomAssocFileLoad::TransientReadError;
            }
        };
        if bytes.is_empty() || bytes.len() > MAX_CUSTOM_ASSOC_BYTES {
            return CustomAssocFileLoad::Loaded(BTreeMap::new());
        }
        CustomAssocFileLoad::Loaded(parse_custom_associated_phrases_bytes(&bytes).unwrap_or_default())
    }

    fn load_custom_english_translation_file(path: &Path) -> CustomAssocFileLoad {
        let meta = match fs::metadata(path) {
            Ok(m) => m,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                return CustomAssocFileLoad::Missing;
            }
            Err(_) => {
                return CustomAssocFileLoad::TransientReadError;
            }
        };
        if !meta.is_file() || meta.len() == 0 || meta.len() > MAX_CUSTOM_ENGLISH_BYTES as u64 {
            return CustomAssocFileLoad::Loaded(BTreeMap::new());
        }
        let bytes = match fs::read(path) {
            Ok(b) => b,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                return CustomAssocFileLoad::Missing;
            }
            Err(_) => {
                return CustomAssocFileLoad::TransientReadError;
            }
        };
        if bytes.is_empty() || bytes.len() > MAX_CUSTOM_ENGLISH_BYTES {
            return CustomAssocFileLoad::Loaded(BTreeMap::new());
        }
        CustomAssocFileLoad::Loaded(
            parse_custom_english_translation_bytes(&bytes).unwrap_or_default(),
        )
    }

    pub fn is_english_translation_enabled(&self) -> bool {
        self.loader_plist
            .root()
            .get_bool("EnableEnglishTranslation", false)
    }

    pub fn has_english_translation_prefix(&self, raw_pat: &str) -> bool {
        let pat = raw_pat.trim().to_ascii_lowercase();
        if pat.is_empty()
            || pat.len() > BLENDED_MAX_KEY_LEN
            || !pat.bytes().all(|b| b.is_ascii_lowercase())
        {
            return false;
        }
        if let Some((k, _)) = self.custom_english.range(pat.clone()..).next() {
            if k.starts_with(&pat) {
                return true;
            }
        }
        let pref = format!("{ENGLISH_KEY_PREFIX}{pat}");
        !self.lexicon.find_unigrams_by_prefix(&pref, 1).is_empty()
    }

    /// Returns `(candidate_text, matched_english_key)` pairs from user custom `英 => 粵` overrides
    /// followed by cooked `@E:` exact hits and (optionally) bounded prefix hits.
    pub fn lookup_english_translation_candidates(
        &self,
        raw_pat: &str,
        allow_prefix: bool,
        limit: usize,
    ) -> Vec<(String, String)> {
        let pat = raw_pat.trim().to_ascii_lowercase();
        if pat.is_empty()
            || pat.len() > BLENDED_MAX_KEY_LEN
            || limit == 0
            || !pat.bytes().all(|b| b.is_ascii_lowercase())
        {
            return Vec::new();
        }
        let mut out: Vec<(String, String)> = Vec::new();
        let mut seen: HashSet<String> = HashSet::new();

        // 1. User custom override (exact match, exact user-defined order)
        if let Some(custom_vals) = self.custom_english.get(&pat) {
            for v in custom_vals {
                if seen.insert(v.clone()) {
                    out.push((v.clone(), pat.clone()));
                    if out.len() >= limit {
                        return out;
                    }
                }
            }
        }

        // 2. Built-in cooked `@E:<pat>` exact match
        let exact_q = format!("{ENGLISH_KEY_PREFIX}{pat}");
        for hit in self.lexicon.find_unigrams(&exact_q) {
            if seen.insert(hit.value.to_string()) {
                out.push((hit.value.to_string(), pat.clone()));
                if out.len() >= limit {
                    return out;
                }
            }
        }

        // 3. Optional bounded prefix matches (`len >= 2`)
        if allow_prefix && pat.len() >= 2 && out.len() < limit {
            for (k, vals) in self.custom_english.range(pat.clone()..) {
                if !k.starts_with(&pat) {
                    break;
                }
                if k == &pat {
                    continue;
                }
                for v in vals {
                    if seen.insert(v.clone()) {
                        out.push((v.clone(), k.clone()));
                        if out.len() >= limit {
                            return out;
                        }
                    }
                }
            }
            let pref_groups = self.lexicon.find_unigrams_by_prefix(&exact_q, 192);
            let mut prefix_scored: Vec<(f32, usize, String, String)> = Vec::new();
            for (qstr, hits) in pref_groups {
                if qstr == exact_q {
                    continue;
                }
                let en_key = qstr.strip_prefix(ENGLISH_KEY_PREFIX).unwrap_or(qstr);
                for hit in hits.into_iter().take(2) {
                    prefix_scored.push((
                        hit.log_prob,
                        en_key.len(),
                        hit.value.to_string(),
                        en_key.to_string(),
                    ));
                }
            }
            prefix_scored.sort_by(|a, b| {
                b.0.partial_cmp(&a.0)
                    .unwrap_or(std::cmp::Ordering::Equal)
                    .then_with(|| a.1.cmp(&b.1))
                    .then_with(|| a.3.cmp(&b.3))
            });
            for (_, _, text, en_key) in prefix_scored {
                if seen.insert(text.clone()) {
                    out.push((text, en_key));
                    if out.len() >= limit {
                        break;
                    }
                }
            }
        }
        out
    }

    pub fn lookup_associated_tails(&self, head_char: &str) -> Vec<String> {
        let written = self.associated_phrase_mode() == AssociatedPhraseMode::Written;
        let builtin = self
            .lexicon
            .find_associated_tails_with_mode(head_char, written);
        let Some(custom) = self.custom_assoc.get(head_char) else {
            return builtin;
        };
        if custom.is_empty() {
            return builtin;
        }
        let mut merged = Vec::with_capacity(
            (custom.len() + builtin.len()).min(ASSOC_MAX_TAILS_PER_HEAD),
        );
        let mut seen: HashSet<String> = HashSet::with_capacity(ASSOC_MAX_TAILS_PER_HEAD);
        for t in custom.iter().chain(builtin.iter()) {
            if merged.len() >= ASSOC_MAX_TAILS_PER_HEAD {
                break;
            }
            if !t.is_empty() && seen.insert(t.clone()) {
                merged.push(t.clone());
            }
        }
        merged
    }

    pub fn convert_output_filters(&self, input: &str) -> String {
        if input.is_empty() || !self.is_simplified_chinese_enabled() {
            return input.to_string();
        }
        self.lexicon.convert_tc2sc(input)
    }

    pub fn check_and_reload_config_if_needed(&mut self, force: bool, signaled: bool) -> bool {
        self.check_and_reload_config_impl(force, signaled, force || signaled)
    }

    pub fn check_and_reload_config_stamps_now(&mut self, signaled: bool) -> bool {
        self.check_and_reload_config_impl(false, signaled, true)
    }

    fn check_and_reload_config_impl(
        &mut self,
        force: bool,
        signaled: bool,
        ignore_throttle: bool,
    ) -> bool {
        let now = win_ffi::tick_count_ms();
        if !ignore_throttle
            && self.last_reload_check_tick != 0
            && now.saturating_sub(self.last_reload_check_tick) < CONFIG_POLL_INTERVAL_MS
        {
            return false;
        }
        self.last_reload_check_tick = now;

        let cins_changed = self.scan_user_cins(false);
        let loader_changed = self.loader_plist.reload_if_changed(force || signaled);
        if self
            .loader_plist
            .root()
            .get_str("PrimaryInputMethod")
            .unwrap_or("")
            .is_empty()
        {
            self.loader_plist
                .root_mut()
                .set_string("PrimaryInputMethod", DEFAULT_PRIMARY_INPUT_METHOD);
        }
        let reconciled = if cins_changed || loader_changed || force || signaled {
            self.reconcile_primary_input_method()
        } else {
            false
        };

        let active_im = self.primary_input_method();
        self.ensure_module_plist_loaded(&active_im);
        let active_switched = active_im != self.last_tracked_module_id;
        let mut module_changed = false;
        for (mod_id, mp) in self.module_plists.iter_mut() {
            let force_this = force || signaled || (active_switched && mod_id == &active_im);
            if mp.reload_if_changed(force_this) {
                module_changed = true;
            }
        }
        self.last_tracked_module_id = active_im;

        let user_canned_path = self.user_dir.join("UserCannedMessages.plist");
        let cur_canned_stamp = win_ffi::file_write_stamp(&user_canned_path);
        let user_canned_txt_path = self.user_dir.join("UserCannedMessages.txt");
        let cur_canned_txt_stamp = win_ffi::file_write_stamp(&user_canned_txt_path);
        let canned_changed = cur_canned_stamp != self.user_canned_stamp
            || cur_canned_txt_stamp != self.user_canned_txt_stamp;

        let custom_assoc_path = self.user_dir.join(CUSTOM_ASSOC_FILENAME);
        let cur_custom_assoc_stamp = win_ffi::file_write_stamp(&custom_assoc_path);
        let custom_assoc_changed =
            self.custom_assoc_retry_pending || cur_custom_assoc_stamp != self.custom_assoc_stamp;

        let custom_english_path = self.user_dir.join(CUSTOM_ENGLISH_FILENAME);
        let cur_custom_english_stamp = win_ffi::file_write_stamp(&custom_english_path);
        let custom_english_changed = self.custom_english_retry_pending
            || cur_custom_english_stamp != self.custom_english_stamp;

        let prev_locale = self.locale.clone();
        let appearance_updated = loader_changed
            || module_changed
            || cins_changed
            || reconciled
            || canned_changed
            || custom_assoc_changed
            || custom_english_changed
            || force
            || signaled;
        if appearance_updated {
            self.refresh_appearance_settings();
        }
        if canned_changed || force || signaled || self.locale != prev_locale {
            self.user_canned_stamp = cur_canned_stamp;
            self.user_canned_txt_stamp = cur_canned_txt_stamp;
            *self
                .symbol_categories
                .lock()
                .unwrap_or_else(|e| e.into_inner()) = None;
        }
        if custom_assoc_changed || force || signaled {
            match Self::load_custom_associated_phrases_file(&custom_assoc_path) {
                CustomAssocFileLoad::Loaded(map) => {
                    self.custom_assoc_stamp = cur_custom_assoc_stamp;
                    self.custom_assoc = map;
                    self.custom_assoc_retry_pending = false;
                }
                CustomAssocFileLoad::Missing => {
                    self.custom_assoc_stamp = None;
                    self.custom_assoc.clear();
                    self.custom_assoc_retry_pending = false;
                }
                CustomAssocFileLoad::TransientReadError => {
                    // Preserve currently loaded custom phrases and leave retry pending until
                    // the transient read lock clears or the file is deleted.
                    self.custom_assoc_retry_pending = true;
                }
            }
        }
        if custom_english_changed || force || signaled {
            match Self::load_custom_english_translation_file(&custom_english_path) {
                CustomAssocFileLoad::Loaded(map) => {
                    self.custom_english_stamp = cur_custom_english_stamp;
                    self.custom_english = map;
                    self.custom_english_retry_pending = false;
                }
                CustomAssocFileLoad::Missing => {
                    self.custom_english_stamp = None;
                    self.custom_english.clear();
                    self.custom_english_retry_pending = false;
                }
                CustomAssocFileLoad::TransientReadError => {
                    self.custom_english_retry_pending = true;
                }
            }
        }

        // Cross-process DEF-002 epoch sync for SmartMandarinUserData.db (phrases, bigrams, generic MRU order)
        let db_path = self.user_phrase_db_path();
        user_db::check_and_reload_user_cache_if_stale(&db_path, &mut self.user_cache);
        appearance_updated
    }

    fn reconcile_primary_input_method(&mut self) -> bool {
        let all = self.available_input_methods();
        if all.is_empty() {
            return false;
        }
        let persisted = self
            .loader_plist
            .root()
            .get_str("PrimaryInputMethod")
            .unwrap_or("")
            .to_string();
        let current = if persisted.is_empty() {
            DEFAULT_PRIMARY_INPUT_METHOD.to_string()
        } else {
            persisted.clone()
        };
        if all
            .iter()
            .any(|im| im.identifier == current && !im.suppressed)
        {
            let cleared = self.in_memory_primary_fallback.take().is_some();
            return cleared;
        }
        let replacement = all
            .iter()
            .find(|im| !im.suppressed)
            .or_else(|| all.first())
            .map(|im| im.identifier.clone());
        let Some(next_id) = replacement else {
            return false;
        };
        if next_id == current {
            self.in_memory_primary_fallback = None;
            return false;
        }
        let is_known_suppressed = all.iter().any(|im| im.identifier == current);
        let is_missing_generic_cin =
            current.starts_with("Generic-") && current.ends_with("-cin");
        if persisted.is_empty() || is_known_suppressed || is_missing_generic_cin {
            self.in_memory_primary_fallback = None;
            self.loader_plist
                .root_mut()
                .set_string("PrimaryInputMethod", &next_id);
            let _ = self.loader_plist.write();
            self.ensure_module_plist_loaded(&next_id);
            self.last_tracked_module_id = next_id;
            return true;
        }
        // Unrecognized non-generic PrimaryInputMethod (e.g. a newer release's built-in IM selected
        // while this older DLL process is still resident during a rolling upgrade): fall back
        // strictly in-memory so this process remains usable without clobbering disk preferences.
        let changed = self.in_memory_primary_fallback.as_deref() != Some(next_id.as_str());
        self.in_memory_primary_fallback = Some(next_id.clone());
        self.ensure_module_plist_loaded(&next_id);
        self.last_tracked_module_id = next_id;
        changed
    }

    fn active_im_use_encoding(&self, module_id: &str) -> String {
        match module_id {
            "SmartCantonese" | "SmartMandarin" | "TraditionalMandarin" => String::new(),
            "HanyuPinyin" => self.hanyu_pinyin_config().use_encoding,
            BLENDED_MIXED_ID => self.blended_mixed_config().use_encoding,
            _ => self.generic_im_config(module_id).use_encoding,
        }
    }

    fn active_im_shift_always_upper(&self, module_id: &str) -> bool {
        match module_id {
            "SmartCantonese" => self.smart_cantonese_config().shift_key_always_commit_uppercase,
            "HanyuPinyin" => self.hanyu_pinyin_config().shift_key_always_commit_uppercase,
            BLENDED_MIXED_ID => self.blended_mixed_config().shift_key_always_commit_uppercase,
            "SmartMandarin" => self.smart_mandarin_config().shift_key_always_commit_uppercase,
            "TraditionalMandarin" => false,
            _ => self.generic_im_config(module_id).shift_key_always_commit_uppercase,
        }
    }

    fn active_im_use_space_as_first_candidate(&self, module_id: &str) -> bool {
        match module_id {
            "SmartCantonese" => self.smart_cantonese_config().use_space_as_first_candidate,
            "HanyuPinyin" => self.hanyu_pinyin_config().use_space_as_first_candidate,
            BLENDED_MIXED_ID => self.blended_mixed_config().use_space_as_first_candidate,
            _ => true,
        }
    }

    pub fn flush_user_cache(&mut self) {
        let db_path = self.user_phrase_db_path();
        let _ = user_db::flush_or_reload_user_cache(&db_path, &mut self.user_cache);
    }

    fn ensure_module_plist_loaded(&mut self, module_id: &str) {
        if module_id.is_empty() || self.module_plists.contains_key(module_id) {
            return;
        }
        let path = self
            .user_dir
            .join(format!("{LOADER_IDENTIFIER}.{module_id}.plist"));
        let pf = PlistFile::open_or_new(path, true);
        self.module_plists.insert(module_id.to_string(), pf);
    }

    fn module_plist_root(&self, module_id: &str) -> Option<&PlistValue> {
        self.module_plists.get(module_id).map(|p| p.root())
    }

    fn smart_cantonese_config(&self) -> SmartCantoneseConfig {
        let mut cfg = SmartCantoneseConfig::default();
        if let Some(root) = self.module_plist_root("SmartCantonese") {
            if let Some(sc) = root.get_str("RomanizationScheme") {
                cfg.scheme = CantoneseScheme::from_name(sc);
            }
            cfg.fuzzy_lazy_sounds = root.get_bool("FuzzyLazySounds", cfg.fuzzy_lazy_sounds);
            cfg.enable_phonological_abbreviations = root.get_bool(
                "EnablePhonologicalAbbreviations",
                cfg.enable_phonological_abbreviations,
            );
            cfg.enable_mixed_phonological_abbreviations = root.get_bool(
                "EnableMixedPhonologicalAbbreviations",
                cfg.enable_mixed_phonological_abbreviations,
            );
            if let Some(sk) = root.get_str("CandidateSelectionKeys") {
                let chars: Vec<char> = sk.chars().collect();
                if chars.len() >= 4 {
                    cfg.selection_keys = chars;
                }
            }
            let bs = root.get_i32("ComposingTextBufferSize", 15);
            cfg.buffer_size = bs.clamp(4, 40) as usize;
            cfg.show_candidate_list_with_space =
                root.get_bool("ShowCandidateListWithSpace", false);
            cfg.clear_composing_text_with_esc =
                root.get_bool("ClearComposingTextWithEsc", true);
            cfg.cursor_at_end_of_target_block =
                root.get_bool("CandidateCursorAtEndOfTargetBlock", false);
            cfg.move_cursor_after_selection = root.get_bool(
                "MoveCursorAfterSelection",
                !cfg.cursor_at_end_of_target_block,
            );
            cfg.use_space_as_first_candidate = root.get_bool(
                "UseSpaceAsFirstCandidateSelectionKey",
                cfg.use_space_as_first_candidate,
            );
            cfg.shift_key_always_commit_uppercase =
                root.get_bool("ShiftKeyAlwaysCommitUppercaseCharacters", true);
            cfg.use_dynamic_frequency = root.get_bool("UseDynamicFrequency", true);
            cfg.allow_numeric_tone_input = root.get_bool("AllowNumericToneInput", false);
            cfg.show_cantonese_pronunciation =
                root.get_bool("ShowCantonesePronunciation", false);
            if let Some(ov) = root.get_str("UseOverrideTable") {
                cfg.use_override_table = ov.trim().to_string();
            }
        }
        cfg
    }

    fn smart_mandarin_config(&self) -> SmartMandarinConfig {
        let mut cfg = SmartMandarinConfig::default();
        if let Some(root) = self.module_plist_root("SmartMandarin") {
            if let Some(ln) = root.get_str("KeyboardLayout") {
                cfg.layout = KeyboardLayout::from_name(ln);
                cfg.selection_keys = cfg.layout.default_selection_keys().chars().collect();
            }
            if let Some(sk) = root.get_str("CandidateSelectionKeys") {
                let chars: Vec<char> = sk.chars().collect();
                if chars.len() >= 4 {
                    cfg.selection_keys = chars;
                }
            }
            let bs = root.get_i32("ComposingTextBufferSize", 15);
            cfg.buffer_size = bs.clamp(4, 40) as usize;
            cfg.show_candidate_list_with_space =
                root.get_bool("ShowCandidateListWithSpace", false);
            cfg.clear_composing_text_with_esc =
                root.get_bool("ClearComposingTextWithEsc", true);
            cfg.cursor_at_end_of_target_block =
                root.get_bool("CandidateCursorAtEndOfTargetBlock", false);
            cfg.move_cursor_after_selection = root.get_bool(
                "MoveCursorAfterSelection",
                !cfg.cursor_at_end_of_target_block,
            );
            cfg.use_space_as_first_candidate =
                root.get_bool("UseSpaceAsFirstCandidateSelectionKey", false);
            cfg.shift_key_always_commit_uppercase =
                root.get_bool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
        }
        cfg
    }

    fn traditional_mandarin_config(&self) -> TraditionalMandarinConfig {
        let mut cfg = TraditionalMandarinConfig::default();
        if let Some(root) = self.module_plist_root("TraditionalMandarin") {
            if let Some(ln) = root.get_str("KeyboardLayout") {
                cfg.layout = KeyboardLayout::from_name(ln);
                cfg.selection_keys = cfg.layout.default_selection_keys().chars().collect();
            }
            if let Some(sk) = root.get_str("CandidateSelectionKeys") {
                let chars: Vec<char> = sk.chars().collect();
                if chars.len() >= 4 {
                    cfg.selection_keys = chars;
                }
            }
            if let Some(enc) = root.get_str("UseCharactersSupportedByEncoding") {
                cfg.use_encoding = enc.trim().to_string();
            }
        }
        cfg
    }

    fn hanyu_pinyin_config(&self) -> HanyuPinyinConfig {
        let mut cfg = HanyuPinyinConfig::default();
        if let Some(root) = self.module_plist_root("HanyuPinyin") {
            if let Some(sk) = root.get_str("CandidateSelectionKeys") {
                let chars: Vec<char> = sk.chars().collect();
                if chars.len() >= 4 {
                    cfg.selection_keys = chars;
                }
            }
            cfg.allow_numeric_tone_input = root.get_bool("AllowNumericToneInput", false);
            cfg.use_dynamic_frequency = root.get_bool("UseDynamicFrequency", true);
            if let Some(ov) = root.get_str("UseOverrideTable") {
                cfg.use_override_table = ov.trim().to_string();
            }
            if let Some(enc) = root.get_str("UseCharactersSupportedByEncoding") {
                cfg.use_encoding = enc.trim().to_string();
            }
            cfg.use_space_as_first_candidate = root.get_bool(
                "UseSpaceAsFirstCandidateSelectionKey",
                cfg.use_space_as_first_candidate,
            );
            cfg.clear_composing_text_with_esc =
                root.get_bool("ClearComposingTextWithEsc", true);
            cfg.shift_key_always_commit_uppercase =
                root.get_bool("ShiftKeyAlwaysCommitUppercaseCharacters", true);
        }
        cfg
    }

    fn blended_mixed_config(&self) -> BlendedMixedConfig {
        let mut cfg = BlendedMixedConfig::default();
        if let Some(root) = self.module_plist_root(BLENDED_MIXED_ID) {
            if let Some(gen) = root.get_str("CangjieGeneration") {
                let t = gen.trim();
                if t == "3" || t == "5" {
                    cfg.cangjie_generation = t.to_string();
                }
            }
            if let Some(enc) = root.get_str("UseCharactersSupportedByEncoding") {
                cfg.use_encoding = enc.trim().to_string();
            }
            cfg.use_dynamic_frequency = root.get_bool("UseDynamicFrequency", true);
            cfg.use_space_as_first_candidate = root.get_bool(
                "UseSpaceAsFirstCandidateSelectionKey",
                cfg.use_space_as_first_candidate,
            );
            cfg.clear_composing_text_with_esc = root.get_bool("ClearComposingTextWithEsc", true);
            cfg.shift_key_always_commit_uppercase =
                root.get_bool("ShiftKeyAlwaysCommitUppercaseCharacters", true);
            if let Some(sk) = root.get_str("CandidateSelectionKeys") {
                let chars: Vec<char> = sk.chars().collect();
                if chars.len() >= 4 {
                    cfg.selection_keys = chars;
                }
            }
        }
        cfg
    }

    fn generic_im_config(&self, module_id: &str) -> GenericImConfig {
        let mut cfg = GenericImConfig::defaults_for(module_id);
        let lower = module_id.to_ascii_lowercase();
        let is_known_preset = lower == "generic-relaxhk-cin"
            || lower == "generic-newyale-cin"
            || lower == "generic-simplex5-hk-cin"
            || lower == "generic-stroke5-cin"
            || ((lower.contains("cj") || lower.contains("simplex")) && lower.ends_with("cin"));
        // Recognize custom Cangjie `.cin` tables (by name/header/radical `%keyname` + key length >= 3)
        // before applying `%max_keystroke`, `%auto_compose`, and per-module user plist overrides
        // (matching OVIMGeneric.cpp:722-728 `*cj*cin` preset).
        if let Some(cin) = self.lookup_cin_table(module_id) {
            if !is_known_preset && cin.is_cangjie_like(module_id) {
                cfg.compose_while_typing = false;
                cfg.clear_reading_on_error = true;
                cfg.should_commit_at_max_radical_length = false;
                cfg.use_dynamic_frequency = false;
                cfg.match_one_char = Some('?');
                cfg.match_zero_or_more_char = Some('*');
                cfg.max_radical_length = 5;
                cfg.send_first_with_space_one_page = true;
            }
            if let Some(mk) = cin.max_keystroke {
                cfg.max_radical_length = mk.clamp(1, 128);
            }
            if let Some(ac) = cin.auto_compose {
                cfg.compose_while_typing = ac;
            }
        }
        if let Some(root) = self.module_plist_root(module_id) {
            cfg.compose_while_typing = root.get_bool("ComposeWhileTyping", cfg.compose_while_typing);
            cfg.clear_reading_on_error = root.get_bool(
                "ClearReadingBufferAtCompositionError",
                cfg.clear_reading_on_error,
            );
            cfg.should_commit_at_max_radical_length = root.get_bool(
                "ShouldCommitAtMaximumRadicalLength",
                cfg.should_commit_at_max_radical_length,
            );
            cfg.use_dynamic_frequency =
                root.get_bool("UseDynamicFrequency", cfg.use_dynamic_frequency);
            if let Some(s) = root.get_str("MatchOneChar") {
                cfg.match_one_char = s.chars().next();
            }
            if let Some(s) = root.get_str("MatchZeroOrMoreChar") {
                cfg.match_zero_or_more_char = s.chars().next();
            }
            let ml = root.get_i32("MaximumRadicalLength", cfg.max_radical_length as i32);
            if ml >= 1 {
                cfg.max_radical_length = ml.min(128) as usize;
            }
            cfg.use_space_as_first_candidate = root.get_bool(
                "UseSpaceAsFirstCandidateSelectionKey",
                cfg.use_space_as_first_candidate,
            );
            cfg.send_first_with_space_one_page = root.get_bool(
                "SendFirstCandidateWithSpaceWithOnePageList",
                cfg.send_first_with_space_one_page,
            );
            if let Some(ov) = root.get_str("UseOverrideTable") {
                cfg.use_override_table = ov.trim().to_string();
            }
            if let Some(enc) = root.get_str("UseCharactersSupportedByEncoding") {
                cfg.use_encoding = enc.trim().to_string();
            }
            cfg.shift_key_always_commit_uppercase = root.get_bool(
                "ShiftKeyAlwaysCommitUppercaseCharacters",
                cfg.shift_key_always_commit_uppercase,
            );
            if lower == "generic-stroke5-cin" {
                cfg.use_numpad_stroke_keys =
                    root.get_bool("UseNumpadStrokeKeys", cfg.use_numpad_stroke_keys);
                cfg.use_uiojkl_stroke_keys =
                    root.get_bool("UseUiojklStrokeKeys", cfg.use_uiojkl_stroke_keys);
            }
        }
        cfg
    }

    fn is_stroke5_wildcard_alias(
        module_id: &str,
        ch: char,
        match_zero_or_more: Option<char>,
        use_uiojkl: bool,
    ) -> bool {
        let wc_alias = if use_uiojkl { 'l' } else { 'o' };
        match_zero_or_more.is_some()
            && module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
            && ch.eq_ignore_ascii_case(&wc_alias)
    }

    /// Maps physical Numpad keys (`MOD_NUMLOCK`) to canonical 5-Stroke keys when the opt-in G6
    /// one-handed Numpad mode (`UseNumpadStrokeKeys`) is enabled on `Generic-stroke5-cin`:
    /// `78945` -> `hspnz` (`一丨丿丶乛`) and `6` -> active wildcard alias (`'l'` in `UIOJKL` mode,
    /// `'o'` in default `JKLUIO` mode, displaying `＊` when `MatchZeroOrMoreChar` is configured).
    /// Always returns `None` when disabled or for any other input method.
    fn map_stroke5_numpad_key(
        module_id: &str,
        cfg: &GenericImConfig,
        ch: char,
    ) -> Option<char> {
        if !cfg.use_numpad_stroke_keys || !module_id.eq_ignore_ascii_case("Generic-stroke5-cin") {
            return None;
        }
        match ch {
            '7' => Some('h'),
            '8' => Some('s'),
            '9' => Some('p'),
            '4' => Some('n'),
            '5' => Some('z'),
            '6' if cfg.match_zero_or_more_char.is_some() => {
                Some(if cfg.use_uiojkl_stroke_keys { 'l' } else { 'o' })
            }
            _ => None,
        }
    }

    fn normalize_generic_query_key(
        module_id: &str,
        cin: &CinTable,
        pat: &str,
        match_zero_or_more: Option<char>,
        use_uiojkl: bool,
    ) -> String {
        if module_id.eq_ignore_ascii_case("Generic-stroke5-cin") {
            if use_uiojkl {
                return pat
                    .chars()
                    .map(|c| match c.to_ascii_lowercase() {
                        'w' | 'u' => 'h',
                        'i' => 's',
                        'a' | 'o' => 'p',
                        'd' | 'j' => 'n',
                        'k' => 'z',
                        'l' => match_zero_or_more.unwrap_or('l'),
                        other => other,
                    })
                    .collect();
            }
            return pat
                .chars()
                .map(|c| match c.to_ascii_lowercase() {
                    'w' | 'j' => 'h',
                    'k' => 's',
                    'a' | 'l' => 'p',
                    'd' | 'u' => 'n',
                    'i' => 'z',
                    'o' => match_zero_or_more.unwrap_or('o'),
                    other => other,
                })
                .collect();
        }
        if cin.case_sensitive {
            pat.to_string()
        } else {
            pat.to_ascii_lowercase()
        }
    }

    /// Upper safety ceiling for exact-key `.cin` candidate buckets (`NewYale v1.0.0` reaches 740
    /// on `ji`, 627 on `chi`/`tsi`, and 473 on `yun`) so every bundled/custom exact-key homophone
    /// remains reachable via paging while still bounding pathological malformed `.cin` files.
    const MAX_EXACT_GENERIC_CANDIDATES: usize = 4096;

    fn lookup_generic_candidates(
        &self,
        module_id: &str,
        cin: &CinTable,
        cfg: &GenericImConfig,
        pat: &str,
        limit: usize,
        cap_exact: bool,
    ) -> (Vec<String>, bool) {
        self.lookup_generic_candidates_inner(module_id, cin, cfg, pat, limit, cap_exact, false)
    }

    fn lookup_generic_candidates_inner(
        &self,
        module_id: &str,
        cin: &CinTable,
        cfg: &GenericImConfig,
        pat: &str,
        limit: usize,
        cap_exact: bool,
        live_prefix_fallback: bool,
    ) -> (Vec<String>, bool) {
        let eff_pat = Self::normalize_generic_query_key(
            module_id,
            cin,
            pat,
            cfg.match_zero_or_more_char,
            cfg.use_uiojkl_stroke_keys,
        );
        let all_wc = !eff_pat.is_empty()
            && eff_pat
                .chars()
                .all(|c| Some(c) == cfg.match_one_char || Some(c) == cfg.match_zero_or_more_char);
        // If a lone wildcard character (such as `?` -> `？` or `*` -> `＊, †, ‡, §` in Cangjie 3)
        // is defined as an exact key in the `.cin` table, serve its exact punctuation entries
        // instead of expanding it as a wildcard.
        let exact_wc_punct = if all_wc && eff_pat.chars().count() == 1 {
            let exact = cin.lookup_exact(&eff_pat);
            if !exact.is_empty() {
                Some(exact)
            } else {
                None
            }
        } else {
            None
        };
        let has_wc = exact_wc_punct.is_none()
            && eff_pat
                .chars()
                .any(|c| Some(c) == cfg.match_one_char || Some(c) == cfg.match_zero_or_more_char);
        let is_cangjie = module_id.eq_ignore_ascii_case("Generic-cj-cin")
            || module_id.eq_ignore_ascii_case("Generic-cj5-hk-cin");
        // Never allow an all-wildcard query (e.g., lone `*` in Cangjie 5) to trigger an unbounded
        // full-table scan + Win32 CP950 check on the UI thread.
        let wc_limit = if has_wc && is_cangjie && !all_wc {
            usize::MAX
        } else {
            limit
        };
        let mut cands = if let Some(exact) = exact_wc_punct {
            exact
        } else {
            cin.lookup_wildcard(
                &eff_pat,
                cfg.match_one_char,
                cfg.match_zero_or_more_char,
                wc_limit,
            )
        };
        if has_wc && is_cangjie && cands.len() > 1 {
            // 1. For `<head>*<tail>` (e.g. `o*f` 人*火 or `t*d` 廿*木), prioritize the paired Quick
            //    table's familiar order (filtered to characters that actually match this Cangjie
            //    generation's wildcard hits).
            let mut prioritized: Vec<String> = Vec::with_capacity(cands.len());
            let mut placed: HashSet<String> = HashSet::new();
            let pat_chars: Vec<char> = eff_pat.chars().collect();
            if pat_chars.len() == 3
                && Some(pat_chars[1]) == cfg.match_zero_or_more_char
                && pat_chars[0].is_ascii_alphabetic()
                && pat_chars[2].is_ascii_alphabetic()
            {
                let paired_quick_id = if module_id.eq_ignore_ascii_case("Generic-cj5-hk-cin") {
                    "Generic-simplex5-hk-cin"
                } else {
                    "Generic-simplex-cin"
                };
                if let Some(quick_tbl) = self.lookup_cin_table(paired_quick_id) {
                    let quick_key: String = [pat_chars[0], pat_chars[2]].iter().collect();
                    let wc_set: HashSet<&str> = cands.iter().map(|s| s.as_str()).collect();
                    for qv in quick_tbl.lookup_exact(&quick_key) {
                        if wc_set.contains(qv.as_str()) && placed.insert(qv.clone()) {
                            prioritized.push(qv);
                        }
                    }
                }
            }
            // 2. Rank remaining wildcard hits by commonness tier (daily Cantonese/Traditional
            //    lexicon -> Big5/HKSCS -> rare CJK extensions) while preserving shortest-code
            //    order within each tier.
            let mut rest: Vec<(u8, String)> = Vec::new();
            for ch in cands.drain(..) {
                if !placed.insert(ch.clone()) {
                    continue;
                }
                let tier = if self.lexicon.has_unigrams(&format!("@CR:{ch}"))
                    || !self.lexicon.find_bpmf_keys_for_char(&ch).is_empty()
                {
                    0u8
                } else if crate::hkscs::is_big5_or_hkscs(&ch) {
                    1u8
                } else {
                    2u8
                };
                rest.push((tier, ch));
            }
            rest.sort_by_key(|(tier, _)| *tier);
            prioritized.extend(rest.into_iter().map(|(_, ch)| ch));
            cands = prioritized;
        }
        // For Hong Kong 5-Stroke (`Generic-stroke5-cin`), also append prefix-matching characters
        // (shortest stroke length first) so typing the first 3–6 strokes surfaces matching chars live.
        // Gather up to `limit.max(256)` when dynamic frequency is enabled so promoted prefix hits
        // beyond `limit` (e.g. punctuation auto-commit `limit = 4`) are still promoted before truncation.
        let exact_before_stroke_prefix = cands.len();
        let mut appended_stroke_prefix = false;
        let stroke_gather_limit = if !has_wc && cfg.use_dynamic_frequency {
            limit.max(256)
        } else {
            limit
        };
        if !has_wc
            && module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
            && cands.len() < stroke_gather_limit
            && !eff_pat.is_empty()
        {
            let mut seen: HashSet<String> = cands.iter().cloned().collect();
            let mut prefix_hits: Vec<(usize, String)> = Vec::new();
            for (k, vals) in cin.entries.range(eff_pat.clone()..) {
                if !k.starts_with(&eff_pat) {
                    break;
                }
                if k == &eff_pat {
                    continue;
                }
                for v in vals {
                    if seen.insert(v.clone()) {
                        prefix_hits.push((k.len(), v.clone()));
                        if prefix_hits.len() >= stroke_gather_limit * 2 {
                            break;
                        }
                    }
                }
                if prefix_hits.len() >= stroke_gather_limit * 2 {
                    break;
                }
            }
            prefix_hits.sort_by_key(|(len, _)| *len);
            for (_, v) in prefix_hits {
                cands.push(v);
                appended_stroke_prefix = true;
                if cands.len() >= stroke_gather_limit {
                    break;
                }
            }
        } else if live_prefix_fallback
            && !has_wc
            && !cap_exact
            && cands.is_empty()
            && eff_pat.chars().count() >= 2
        {
            // For live `ComposeWhileTyping = true` phonetic/custom `.cin` tables (e.g. `Relaxhk.cin`,
            // `NewYale.cin`), intermediate valid prefixes like `cheu` / `cheun` (before `cheuk` /
            // `cheung`) or `jeu` / `jeun` (before `jeuk` / `jeung`) have zero exact entries. Surface
            // shortest-key prefix completions so the Chinese word selector never vanishes mid-syllable.
            let filter_enc = !cfg.use_encoding.is_empty()
                && !module_id.to_ascii_lowercase().contains("ehq");
            let mut by_len: BTreeMap<usize, Vec<String>> = BTreeMap::new();
            let mut seen_per_len: BTreeMap<usize, HashSet<String>> = BTreeMap::new();
            let mut cutoff_len = usize::MAX;
            let mut scanned_keys: usize = 0;
            const MAX_PREFIX_SCAN_KEYS: usize = 8192;
            for (k, vals) in cin.entries.range(eff_pat.clone()..) {
                if !k.starts_with(&eff_pat) {
                    break;
                }
                if k == &eff_pat {
                    continue;
                }
                scanned_keys += 1;
                if scanned_keys > MAX_PREFIX_SCAN_KEYS {
                    break;
                }
                let klen = k.len();
                if klen > cutoff_len {
                    continue;
                }
                let bucket = by_len.entry(klen).or_default();
                if bucket.len() >= limit {
                    continue;
                }
                let bucket_seen = seen_per_len.entry(klen).or_default();
                let mut added = false;
                for v in vals {
                    if filter_enc && !Self::matches_encoding_filter(&cfg.use_encoding, v) {
                        continue;
                    }
                    if bucket_seen.insert(v.clone()) {
                        bucket.push(v.clone());
                        added = true;
                        if bucket.len() >= limit {
                            break;
                        }
                    }
                }
                if added {
                    let mut cumulative: usize = 0;
                    for (&blen, bvals) in &by_len {
                        cumulative = cumulative.saturating_add(bvals.len());
                        if cumulative >= limit {
                            cutoff_len = blen;
                            break;
                        }
                    }
                }
            }
            let mut seen: HashSet<String> = HashSet::new();
            for (_, vals) in by_len {
                for v in vals {
                    if seen.insert(v.clone()) {
                        cands.push(v);
                        appended_stroke_prefix = true;
                        if cands.len() >= limit {
                            break;
                        }
                    }
                }
                if cands.len() >= limit {
                    break;
                }
            }
        }
        if !cfg.use_encoding.is_empty() && !module_id.to_ascii_lowercase().contains("ehq") {
            cands.retain(|c| Self::matches_encoding_filter(&cfg.use_encoding, c));
        }
        // Promote MRU / dynamic-frequency candidates BEFORE truncating to `effective_cap` so
        // auto-commit queries with small limits (e.g. punctuation auto-commit `limit = 4`) honor
        // promoted #1 choices even when their static table index was `>= 4`.
        if !has_wc && cfg.use_dynamic_frequency && cands.len() > 1 {
            if let Some(ordered) = self
                .user_cache
                .generic_orders
                .get(&(module_id.to_string(), eff_pat))
            {
                let mut reordered = Vec::with_capacity(cands.len());
                let mut seen: HashSet<&str> = HashSet::new();
                for entry in ordered {
                    let preferred = entry.candidate.as_str();
                    if cands.iter().any(|c| c == preferred) && seen.insert(preferred) {
                        reordered.push(entry.candidate.clone());
                    }
                }
                for orig in &cands {
                    if seen.insert(orig.as_str()) {
                        reordered.push(orig.clone());
                    }
                }
                cands = reordered;
            }
        }
        let effective_cap = if has_wc || cap_exact {
            limit
        } else if appended_stroke_prefix {
            limit
                .max(exact_before_stroke_prefix)
                .min(Self::MAX_EXACT_GENERIC_CANDIDATES)
        } else {
            Self::MAX_EXACT_GENERIC_CANDIDATES
        };
        if cands.len() > effective_cap {
            cands.truncate(effective_cap);
        }
        (cands, has_wc)
    }

    pub(crate) fn matches_encoding_filter(use_encoding: &str, candidate: &str) -> bool {
        if use_encoding.eq_ignore_ascii_case("BIG-5") {
            win_ffi::is_cp950_encodable(candidate)
        } else if use_encoding.eq_ignore_ascii_case("BIG5-HKSCS") {
            crate::hkscs::is_big5_or_hkscs(candidate)
        } else {
            true
        }
    }

    fn cin_localized_name_without_decode(&self, module_id: &str, locale: &str) -> Option<String> {
        if let Some(u) = self.user_cins.get(module_id).or_else(|| {
            self.user_cins
                .iter()
                .find(|(k, _)| k.eq_ignore_ascii_case(module_id))
                .map(|(_, v)| v)
        }) {
            return Some(u.localized_name(locale));
        }
        self.lexicon.system_cin_localized_name(module_id, locale)
    }

    fn lookup_cin_table(&self, module_id: &str) -> Option<Arc<CinTable>> {
        self.user_cins
            .get(module_id)
            .cloned()
            .or_else(|| {
                self.user_cins
                    .iter()
                    .find(|(k, _)| k.eq_ignore_ascii_case(module_id))
                    .map(|(_, v)| v.clone())
            })
            .or_else(|| self.lexicon.system_cin(module_id))
    }

    fn active_generic_claims_structural_radical(&self, active_im: &str, ch: char) -> bool {
        if matches!(
            active_im,
            "SmartCantonese" | "SmartMandarin" | "TraditionalMandarin"
        ) {
            return false;
        }
        let Some(cin) = self.lookup_cin_table(active_im) else {
            return false;
        };
        let cfg = self.generic_im_config(active_im);
        cin.is_structural_radical_key(ch, cfg.match_one_char, cfg.match_zero_or_more_char)
    }

    fn scan_user_cins(&mut self, force: bool) -> bool {
        let mut current_stamps: BTreeMap<PathBuf, (u64, u64)> = BTreeMap::new();
        let data_gen_dir = self.data_dir.join("DataTables").join("Generic");
        let user_gen_dir = self.user_dir.join("DataTables").join("Generic");
        let collect_dir =
            |dir: &Path, stamps: &mut BTreeMap<PathBuf, (u64, u64)>| -> Result<Vec<PathBuf>, ()> {
                let mut files = Vec::new();
                if win_ffi::file_write_stamp(dir).is_none() {
                    return Ok(files);
                }
                let entries = fs::read_dir(dir).map_err(|_| ())?;
                for entry in entries.flatten() {
                    let path = entry.path();
                    let is_staging_tmp = path
                        .file_name()
                        .and_then(|n| n.to_str())
                        .map(|n| n.to_ascii_lowercase().contains(".tmp."))
                        .unwrap_or(false);
                    if !is_staging_tmp
                        && path
                            .extension()
                            .and_then(|e| e.to_str())
                            .map(|e| e.eq_ignore_ascii_case("cin"))
                            .unwrap_or(false)
                    {
                        let stamp = win_ffi::file_write_stamp(&path).unwrap_or((1, 0));
                        stamps.insert(path.clone(), stamp);
                        files.push(path);
                    }
                }
                files.sort();
                Ok(files)
            };
        let Ok(data_files) = collect_dir(&data_gen_dir, &mut current_stamps) else {
            return false;
        };
        let user_files = if user_gen_dir == data_gen_dir {
            Vec::new()
        } else {
            match collect_dir(&user_gen_dir, &mut current_stamps) {
                Ok(files) => files,
                Err(()) => return false,
            }
        };
        if !force && current_stamps == self.user_cin_stamps {
            return false;
        }
        let prev_cins = std::mem::take(&mut self.user_cins);
        let mut committed_stamps = current_stamps;
        // Load `data_dir` tables FIRST and `user_dir` tables SECOND so user `.cin` tables ALWAYS
        // override same-named system/shared `data_dir` tables regardless of drive letters or casing.
        for (is_user_tier, files) in [(false, data_files), (true, user_files)] {
            for path in files {
                // Match PreferencesForm.cs / CinHelper.cs (`"Generic-" + fileName.Replace('.', '-')`)
                // preserving case and replacing all dots (e.g. `Boshiamy.v2.cin` -> `Generic-Boshiamy-v2-cin`).
                if let Some(file_name) = path.file_name().and_then(|s| s.to_str()) {
                    let id = format!("Generic-{}", file_name.replace('.', "-"));
                    match CinTable::parse_file(&id, &path) {
                        Ok(tbl) => {
                            if !tbl.entries.is_empty() {
                                if is_user_tier {
                                    self.user_cins.retain(|k, _| !k.eq_ignore_ascii_case(&id));
                                }
                                self.user_cins.insert(id, Arc::new(tbl));
                            }
                        }
                        Err(_) => {
                            // Omit transiently unreadable file from committed stamps so the next
                            // poll retries cleanly, and retain any previously loaded table for `id`.
                            committed_stamps.remove(&path);
                            if let Some((prev_key, prev_tbl)) = prev_cins
                                .iter()
                                .find(|(k, _)| k.eq_ignore_ascii_case(&id))
                            {
                                if !self
                                    .user_cins
                                    .keys()
                                    .any(|k| k.eq_ignore_ascii_case(&id))
                                {
                                    self.user_cins
                                        .insert(prev_key.clone(), Arc::clone(prev_tbl));
                                }
                            }
                        }
                    }
                }
            }
        }
        self.user_cin_stamps = committed_stamps;
        true
    }

    fn refresh_appearance_settings(&mut self) {
        let root = self.loader_plist.root();
        let mut app = AppearanceSettings::default();
        if let Some(style) = root.get_str("OneDimensionalCandidatePanelStyle") {
            app.horizontal_candidate_panel = style == "horizontal";
        }
        if let Some(tm) = root.get_str("Win11ThemeMode") {
            if matches!(tm, "Auto" | "Dark" | "Light" | "Classic") {
                app.theme_mode = tm.to_string();
            }
        }
        let sz = root.get_i32("CandidateListFontSize", 14);
        if (11..=28).contains(&sz) {
            app.candidate_font_size = sz;
        }
        app.show_notify_window = root.get_bool("ShouldUseNotifyWindow", false);
        app.play_sound_on_typing_error = root.get_bool("ShouldPlaySoundOnTypingError", true);
        app.ignore_shift_toggle = root.get_bool("IgnoreShiftAsAlphanumericModeToggleKey", true);
        app.commit_raw_ascii_on_shift_toggle =
            root.get_bool("CommitRawAsciiOnShiftToggle", false);
        app.toggle_full_width_with_shift_space =
            root.get_bool("ToggleFullWidthWithShiftSpace", false);
        app.caps_lock_alphanumeric =
            root.get_bool("EnablesCapsLockAsAlphanumericModeToggle", false);
        if let Some(mode) = root.get_str("InitialInputMode") {
            if matches!(mode, "Chinese" | "English") {
                app.initial_input_mode = mode.to_string();
            }
        }
        app.chinese_converter_toggle_key = match root.get_str("ChineseConverterToggleKey") {
            Some(s) => {
                if s.eq_ignore_ascii_case("none") || s.is_empty() {
                    String::new()
                } else {
                    s.chars()
                        .next()
                        .filter(|c| c.is_ascii_alphanumeric())
                        .map(|c| c.to_ascii_lowercase().to_string())
                        .unwrap_or_default()
                }
            }
            None => String::new(),
        };
        let eff_locale = root
            .get_str("UiLanguage")
            .filter(|s| !s.trim().is_empty())
            .map(|s| s.trim().to_string())
            .unwrap_or_else(|| self.startup_locale.clone());
        app.ui_language = eff_locale.clone();
        self.locale = eff_locale;
        app.toggle_im_with_ctrl_backslash =
            root.get_bool("ToggleInputMethodWithControlBackslash", true);
        app.repeat_last_commit_text_key = match root.get_str("RepeatLastCommitTextKey") {
            Some(s) => {
                if s.eq_ignore_ascii_case("none") || s.is_empty() {
                    String::new()
                } else {
                    s.chars()
                        .next()
                        .filter(|c| c.is_ascii_alphanumeric())
                        .map(|c| c.to_ascii_lowercase().to_string())
                        .unwrap_or_default()
                }
            }
            None => String::new(),
        };
        app.one_key_trigger = match root.get_str("OneKeyTriggerKey") {
            Some(s) => {
                if s.eq_ignore_ascii_case("none") || s.is_empty() {
                    String::new()
                } else {
                    s.chars()
                        .next()
                        .filter(|&c| c == '`' || c == '~')
                        .map(|c| c.to_string())
                        .unwrap_or_default()
                }
            }
            None => String::new(),
        };
        app.show_floating_bar = if root.get_str("ShouldShowFloatingBar").is_some() {
            root.get_bool("ShouldShowFloatingBar", true)
        } else if root.get_str("ShouldUseSystemTray").is_some() {
            !root.get_bool("ShouldUseSystemTray", false)
        } else {
            true
        };
        app.floating_bar_mini_mode = if root.get_str("FloatingBarMiniMode").is_some() {
            root.get_bool("FloatingBarMiniMode", false)
        } else {
            root.get_bool("ShouldUseMiniMode", false)
        };
        app.floating_bar_pos_x = root.get_i32("FloatingBarPosX", -1);
        app.floating_bar_pos_y = root.get_i32("FloatingBarPosY", -1);
        app.transparent_status_bar = root.get_bool("ShouldUseTransparentStatusBar", false);
        app.use_floating_input_buffer = root.get_bool("ShouldUseFloatingInputBuffer", false);
        app.keyboard_follow_cursor = root.get_bool("KeyboardFormShouldFollowCursor", true);
        app.highlight_color = root
            .get_str("HighlightColor")
            .unwrap_or("")
            .trim()
            .to_string();
        app.background_color = root
            .get_str("CandidateWindowBackgroundColor")
            .or_else(|| root.get_str("BackgroundColor"))
            .unwrap_or("")
            .trim()
            .to_string();
        app.text_color = root
            .get_str("CandidateWindowTextColor")
            .or_else(|| root.get_str("TextColor"))
            .unwrap_or("")
            .trim()
            .to_string();
        app.last_symbol_table_page = root.get_i32("LastSymbolTablePage", 0).max(0);
        self.appearance = app;
    }

    fn build_symbol_categories(&self) -> Vec<SymbolCategory> {
        let mut categories = Vec::new();

        let canned_xml = user_db::fetch_or_seed_user_persistence(
            &self.user_dir,
            "canned_messages",
            &self.lexicon.canned_messages_xml,
        );
        let sys_cats = parse_canned_categories_from_xml_for_locale(&canned_xml, &self.locale);
        let has_sys_common = sys_cats.iter().any(|c| {
            c.name == "常用符號"
                || c.name == "常用符号"
                || c.name.eq_ignore_ascii_case("Common")
        });
        let has_sys_cats = !sys_cats.is_empty();
        if !has_sys_common {
            // Offline / synthetic fallback when CannedMessages.plist has no Common category.
            categories.push(builtin_common_punctuation_category(&self.locale));
        }
        categories.extend(sys_cats);

        // Merge user-editable custom categories/snippets from %APPDATA%\KeyKey\UserCannedMessages.plist
        let user_canned_path = self.user_dir.join("UserCannedMessages.plist");
        let mut user_plist_cats = Vec::new();
        if let Ok(user_xml) = fs::read_to_string(&user_canned_path) {
            user_plist_cats = parse_canned_categories_from_xml_for_locale(&user_xml, &self.locale);
        }

        // Also support classic %APPDATA%\KeyKey\UserCannedMessages.txt (one message or Label\tValue per line)
        let user_txt_path = self.user_dir.join("UserCannedMessages.txt");
        let mut txt_items = Vec::new();
        let mut txt_labels = Vec::new();
        if let Ok(raw_bytes) = fs::read(&user_txt_path) {
            let txt_str = if raw_bytes.starts_with(&[0xEF, 0xBB, 0xBF]) {
                String::from_utf8_lossy(&raw_bytes[3..]).into_owned()
            } else if raw_bytes.starts_with(&[0xFF, 0xFE]) && raw_bytes.len() >= 2 {
                let u16s: Vec<u16> = raw_bytes[2..]
                    .chunks_exact(2)
                    .map(|c| u16::from_le_bytes([c[0], c[1]]))
                    .collect();
                String::from_utf16_lossy(&u16s)
            } else if raw_bytes.starts_with(&[0xFE, 0xFF]) && raw_bytes.len() >= 2 {
                let u16s: Vec<u16> = raw_bytes[2..]
                    .chunks_exact(2)
                    .map(|c| u16::from_be_bytes([c[0], c[1]]))
                    .collect();
                String::from_utf16_lossy(&u16s)
            } else {
                String::from_utf8_lossy(&raw_bytes).into_owned()
            };
            for raw_line in txt_str.lines() {
                let line = raw_line.trim();
                if line.is_empty() {
                    continue;
                }
                if let Some((lbl, val)) = line.split_once('\t') {
                    let lbl = lbl.trim();
                    let val = val.trim();
                    if !val.is_empty() {
                        txt_labels.push(if lbl.is_empty() { val.to_string() } else { lbl.to_string() });
                        txt_items.push(val.to_string());
                    }
                } else {
                    txt_labels.push(line.to_string());
                    txt_items.push(line.to_string());
                }
            }
        }

        let user_def_name = UiLocale::from_tag(&self.locale)
            .pick("用戶自訂", "用户自定义", "User Defined")
            .to_string();
        let mut has_user_defined = false;
        for mut cat in user_plist_cats {
            let is_ud = cat.name.eq_ignore_ascii_case("User Defined")
                || cat.name == "用戶自訂"
                || cat.name == "使用者自訂"
                || cat.name == "用户自定义";
            if is_ud {
                cat.items.extend(txt_items.drain(..));
                cat.labels.extend(txt_labels.drain(..));
                has_user_defined = true;
            }
            categories.push(cat);
        }
        if !has_user_defined && (has_sys_cats || !txt_items.is_empty()) {
            categories.push(SymbolCategory {
                name: user_def_name,
                items: txt_items,
                labels: txt_labels,
                is_button_list: false,
            });
        }
        categories
    }

    fn compute_reverse_lookup_tooltip(&self, committed: &str, active_im: &str) -> String {
        let rev_id = self.active_reverse_lookup();
        if rev_id.is_empty() || committed.is_empty() {
            return String::new();
        }
        let target = rev_id.strip_prefix("ReverseLookup-").unwrap_or("");
        if target == active_im
            || (active_im.contains("Mandarin") && target == "Mandarin-bpmf-cin")
            || (active_im == "SmartCantonese"
                && self.smart_cantonese_config().scheme == CantoneseScheme::NewYale
                && target == "Generic-NewYale-cin")
        {
            return String::new();
        }
        // Select the trailing contiguous non-ASCII character run so characters separated by ASCII
        // (e.g. "香ABC港") are never joined into a phrase the user did not commit.
        let mut cjk_chars: Vec<String> = Vec::new();
        for c in committed.chars().rev() {
            if !c.is_ascii() {
                cjk_chars.push(c.to_string());
            } else if !cjk_chars.is_empty() {
                break;
            }
        }
        cjk_chars.reverse();
        if cjk_chars.is_empty() {
            return String::new();
        }
        // Support single characters AND 2..=4 character idioms/phrases cleanly.
        let targets: &[String] = if cjk_chars.len() <= 4 {
            &cjk_chars
        } else {
            &cjk_chars[cjk_chars.len() - 1..]
        };
        let label_target: String = targets.concat();
        let ui_loc = UiLocale::from_tag(&self.locale);
        let rev_word = ui_loc.pick("反查", "反查", " Lookup");

        let canto_scheme = match target {
            "Cantonese-Yale" => Some((CantoneseScheme::Yale, ui_loc.pick("耶魯", "耶鲁", "Yale"))),
            "Cantonese-Jyutping" => Some((CantoneseScheme::Jyutping, ui_loc.pick("粵拼", "粤拼", "Jyutping"))),
            "Cantonese-SidneyLau" => Some((CantoneseScheme::SidneyLau, ui_loc.pick("劉錫祥", "刘锡祥", "Sidney Lau"))),
            "Cantonese-EduHK" => Some((CantoneseScheme::EduHK, ui_loc.pick("教院", "教院", "EduHK"))),
            _ => None,
        };
        if let Some((scheme, label)) = canto_scheme {
            if active_im == "SmartCantonese" && self.smart_cantonese_config().scheme == scheme {
                return String::new();
            }
            if targets.len() == 1 {
                let readings = cantonese::lookup_cantonese_readings(&self.lexicon, &targets[0]);
                if readings.is_empty() {
                    return String::new();
                }
                return format!(
                    "{label}{rev_word} {}: {}",
                    targets[0],
                    cantonese::format_reverse_lookup_for_scheme(scheme, &readings)
                );
            }
            let mut per_char = Vec::new();
            for ch in targets {
                let readings = cantonese::lookup_cantonese_readings(&self.lexicon, ch);
                if let Some(&first) = readings.first() {
                    let formatted = if scheme == CantoneseScheme::Yale {
                        format!(
                            "{} ({})",
                            cantonese::jyutping_to_yale_diacritic(first),
                            cantonese::jyutping_to_yale_ascii(first)
                        )
                    } else {
                        cantonese::jyutping_toned_to_scheme(scheme, first, true)
                    };
                    per_char.push(formatted);
                } else {
                    per_char.push("?".to_string());
                }
            }
            if per_char.iter().all(|s| s == "?") {
                return String::new();
            }
            return format!("{label}{rev_word} {label_target}: {}", per_char.join(" · "));
        }
        if target == "Mandarin-bpmf-cin" {
            let label = ui_loc.pick("注音", "注音", "Bopomofo");
            if targets.len() == 1 {
                let keys = self.lexicon.find_bpmf_keys_for_char(&targets[0]);
                if keys.is_empty() {
                    return String::new();
                }
                let mut readings = Vec::new();
                for k in keys {
                    let composed = BopomofoSyllable::from_absolute_order_string(&k).composed_string();
                    if !composed.is_empty() && !readings.contains(&composed) {
                        readings.push(composed);
                    }
                }
                if readings.is_empty() {
                    return String::new();
                }
                return format!("{label}{rev_word} {}: {}", targets[0], readings.join(" / "));
            }
            let mut per_char = Vec::new();
            for ch in targets {
                let first = self
                    .lexicon
                    .find_bpmf_keys_for_char(ch)
                    .into_iter()
                    .map(|k| BopomofoSyllable::from_absolute_order_string(&k).composed_string())
                    .find(|s| !s.is_empty());
                per_char.push(first.unwrap_or_else(|| "?".to_string()));
            }
            if per_char.iter().all(|s| s == "?") {
                return String::new();
            }
            return format!("{label}{rev_word} {label_target}: {}", per_char.join(" · "));
        }
        if target == "Mandarin-bpmf-cin-HanyuPinyin" {
            let active_is_pinyin = active_im == "HanyuPinyin"
                || (active_im == "SmartMandarin"
                    && self.smart_mandarin_config().layout == KeyboardLayout::HanyuPinyin)
                || (active_im == "TraditionalMandarin"
                    && self.traditional_mandarin_config().layout == KeyboardLayout::HanyuPinyin);
            if active_is_pinyin {
                return String::new();
            }
            let label = ui_loc.pick("漢語拼音", "汉语拼音", "Pinyin");
            let format_char_pinyins = |ch: &str| -> Vec<String> {
                let mut pinyins = Vec::new();
                for tok in pinyin::lookup_pinyin_readings(&self.lexicon, ch) {
                    let py = pinyin::format_toned_token_diacritic(tok);
                    if !py.is_empty() && !pinyins.contains(&py) {
                        pinyins.push(py);
                    }
                }
                if pinyins.is_empty() {
                    for k in self.lexicon.find_bpmf_keys_for_char(ch) {
                        let syl = BopomofoSyllable::from_absolute_order_string(&k);
                        if let Some((base, tone)) = pinyin::bopomofo_syllable_to_canonical_pinyin(syl) {
                            let py = pinyin::format_pinyin_diacritic(base, tone);
                            if !py.is_empty() && !pinyins.contains(&py) {
                                pinyins.push(py);
                            }
                        }
                    }
                }
                pinyins
            };
            if targets.len() == 1 {
                let pinyins = format_char_pinyins(&targets[0]);
                if pinyins.is_empty() {
                    return String::new();
                }
                return format!("{label}{rev_word} {}: {}", targets[0], pinyins.join(" / "));
            }
            let mut per_char = Vec::new();
            for ch in targets {
                let first = format_char_pinyins(ch).into_iter().next();
                per_char.push(first.unwrap_or_else(|| "?".to_string()));
            }
            if per_char.iter().all(|s| s == "?") {
                return String::new();
            }
            return format!("{label}{rev_word} {label_target}: {}", per_char.join(" · "));
        }
        if let Some(cin) = self.lookup_cin_table(target) {
            let exact_rads = cin.reverse_lookup_radicals(committed);
            if !exact_rads.is_empty() {
                return format!(
                    "{}{rev_word} {committed}: {}",
                    cin.localized_name(&self.locale),
                    exact_rads.join(" / ")
                );
            }
            if targets.len() == 1 {
                let rads = cin.reverse_lookup_radicals(&targets[0]);
                if !rads.is_empty() {
                    return format!(
                        "{}{rev_word} {}: {}",
                        cin.localized_name(&self.locale),
                        targets[0],
                        rads.join(" / ")
                    );
                }
            } else {
                let mut per_char = Vec::new();
                for ch in targets {
                    let rads = cin.reverse_lookup_radicals(ch);
                    per_char.push(rads.into_iter().next().unwrap_or_else(|| "?".to_string()));
                }
                if !per_char.iter().all(|s| s == "?") {
                    return format!(
                        "{}{rev_word} {label_target}: {}",
                        cin.localized_name(&self.locale),
                        per_char.join(" · ")
                    );
                }
            }
        }
        String::new()
    }
}

pub fn builtin_common_punctuation_category(locale: &str) -> SymbolCategory {
    let name = UiLocale::from_tag(locale).pick("常用標點", "常用标点", "Common Punctuation");
    let items: Vec<String> = [
        "，", "。", "、", "；", "：", "？", "！", "「", "」", "『", "』", "（", "）",
        "【", "】", "《", "》", "〈", "〉", "……", "——", "・", "～", "－", "＋", "＝",
        "※", "★", "☆", "●", "○", "→", "←",
    ]
    .iter()
    .map(|s| s.to_string())
    .collect();
    let labels = items.clone();
    SymbolCategory {
        name: name.to_string(),
        is_button_list: true,
        items,
        labels,
    }
}

pub fn parse_canned_categories_from_xml_for_locale(xml: &str, locale: &str) -> Vec<SymbolCategory> {
    let mut out = Vec::new();
    if xml.is_empty() {
        return out;
    }
    let Ok(root) = parse_plist_str(xml) else {
        return out;
    };
    let Some(msgs) = root.get("CannedMessages").and_then(|v| v.as_array()) else {
        return out;
    };
    for cat_val in msgs {
        let Some(cat_dict) = cat_val.as_dict() else {
            continue;
        };
        let name_str = match cat_dict.get("Name") {
            Some(PlistValue::String(s)) => s.clone(),
            Some(PlistValue::Dict(d)) => {
                let picked = match UiLocale::from_tag(locale) {
                    UiLocale::En => d.get(locale).or_else(|| d.get("en")),
                    UiLocale::ZhCn => d
                        .get(locale)
                        .or_else(|| d.get("zh_CN"))
                        .or_else(|| d.get("zh-CN"))
                        .or_else(|| d.get("zh_HK"))
                        .or_else(|| d.get("zh_TW")),
                    UiLocale::ZhHk => d
                        .get(locale)
                        .or_else(|| d.get("zh_HK"))
                        .or_else(|| d.get("zh-HK"))
                        .or_else(|| d.get("zh_TW")),
                };
                let raw_name = picked
                    .or_else(|| d.get("en"))
                    .or_else(|| d.get("zh_TW"))
                    .and_then(|v| v.as_str())
                    .unwrap_or("");
                if raw_name == "Commmon" {
                    "Common".to_string()
                } else {
                    raw_name.to_string()
                }
            }
            _ => String::new(),
        };
        if name_str.is_empty() {
            continue;
        }
        let items_arr = cat_dict
            .get("Buttons")
            .or_else(|| cat_dict.get("Messages"))
            .and_then(|v| v.as_array());
        let Some(items_arr) = items_arr else {
            continue;
        };
        let is_btn = cat_dict
            .get("IsSymbolButtonList")
            .or_else(|| cat_dict.get("IsButtonList"))
            .and_then(|v| v.as_str())
            .map(|s| s.eq_ignore_ascii_case("true"))
            .unwrap_or(false);
        let mut items = Vec::new();
        let mut labels = Vec::new();
        for iv in items_arr {
            match iv {
                PlistValue::String(s) if !s.is_empty() => {
                    labels.push(s.clone());
                    items.push(s.clone());
                }
                PlistValue::Dict(d) => {
                    let val = d
                        .get("Text")
                        .or_else(|| d.get("Value"))
                        .or_else(|| d.get("Name"))
                        .and_then(|v| v.as_str())
                        .unwrap_or("");
                    let lbl = d
                        .get("Name")
                        .and_then(|v| v.as_str())
                        .filter(|s| !s.is_empty())
                        .unwrap_or(val);
                    if !val.is_empty() {
                        labels.push(lbl.to_string());
                        items.push(val.to_string());
                    }
                }
                _ => {}
            }
        }
        if !items.is_empty() {
            out.push(SymbolCategory {
                name: name_str,
                items,
                labels,
                is_button_list: is_btn,
            });
        }
    }
    out
}

#[derive(Debug, Clone)]
struct BlendedCandidate {
    text: String,
    annotation: String,
    dynamic_key: Option<(String, String)>,
}

#[derive(Debug, Clone)]
enum CandidateState {
    None,
    Smart(Vec<CandidateChoice>),
    Cantonese {
        choices: Vec<CantoneseCandidateChoice>,
        annotations: Vec<String>,
        focused: bool,
        extra_en: Vec<(String, String)>,
    },
    Pinyin {
        choices: Vec<PinyinCandidate>,
        focused: bool,
        extra_en: Vec<(String, String)>,
    },
    Traditional(Vec<String>),
    Generic {
        items: Vec<String>,
        annotations: Vec<String>,
        live_compose: bool,
        module_id: String,
        query_key: String,
        is_wildcard: bool,
    },
    Blended {
        items: Vec<BlendedCandidate>,
        query_key: String,
        live_compose: bool,
    },
    Associated(Vec<String>),
    OneKey(Vec<(String, String)>),
}

impl CandidateState {
    fn is_visible(&self) -> bool {
        !matches!(self, Self::None)
    }

    fn total_len(&self) -> usize {
        match self {
            Self::None => 0,
            Self::Smart(v) => v.len(),
            Self::Cantonese {
                choices, extra_en, ..
            } => choices.len() + extra_en.len(),
            Self::Pinyin {
                choices, extra_en, ..
            } => choices.len() + extra_en.len(),
            Self::Traditional(v) => v.len(),
            Self::Generic { items, .. } => items.len(),
            Self::Blended { items, .. } => items.len(),
            Self::Associated(v) => v.len(),
            Self::OneKey(v) => v.len(),
        }
    }

    fn all_texts(&self) -> Vec<String> {
        match self {
            Self::None => Vec::new(),
            Self::Smart(v) => v.iter().map(|c| c.text.clone()).collect(),
            Self::Cantonese {
                choices, extra_en, ..
            } => {
                let mut v: Vec<String> = choices.iter().map(|c| c.text.clone()).collect();
                v.extend(extra_en.iter().map(|(t, _)| t.clone()));
                v
            }
            Self::Pinyin {
                choices, extra_en, ..
            } => {
                let mut v: Vec<String> = choices.iter().map(|c| c.text.clone()).collect();
                v.extend(extra_en.iter().map(|(t, _)| t.clone()));
                v
            }
            Self::Traditional(v) => v.clone(),
            Self::Generic { items, .. } => items.clone(),
            Self::Blended { items, .. } => items.iter().map(|c| c.text.clone()).collect(),
            Self::Associated(v) => v.clone(),
            Self::OneKey(v) => v.iter().map(|(disp, _)| disp.clone()).collect(),
        }
    }

    fn all_annotations(&self) -> Vec<String> {
        match self {
            Self::Cantonese {
                choices,
                annotations,
                extra_en,
                ..
            } => {
                let has_choice_ann =
                    annotations.len() == choices.len() && annotations.iter().any(|a| !a.is_empty());
                if !has_choice_ann && extra_en.is_empty() {
                    Vec::new()
                } else {
                    let mut v = if has_choice_ann {
                        annotations.clone()
                    } else {
                        vec![String::new(); choices.len()]
                    };
                    v.extend(extra_en.iter().map(|(_, a)| a.clone()));
                    v
                }
            }
            Self::Pinyin {
                choices, extra_en, ..
            } => {
                if extra_en.is_empty() {
                    Vec::new()
                } else {
                    let mut v = vec![String::new(); choices.len()];
                    v.extend(extra_en.iter().map(|(_, a)| a.clone()));
                    v
                }
            }
            Self::Generic { annotations, .. } => annotations.clone(),
            Self::Blended { items, .. } => items.iter().map(|c| c.annotation.clone()).collect(),
            _ => Vec::new(),
        }
    }
}

pub struct EngineSession {
    active_im: String,
    smart: SmartMandarinComposer,
    cantonese: SmartCantoneseComposer,
    pinyin: HanyuPinyinComposer,
    bpmf: BopomofoReadingBuffer,
    generic_keys: Vec<char>,
    generic_raw_keys: Vec<char>,
    english_fallback_keys: String,
    eval_mode: bool,
    eval_expr: String,
    one_key_mode: bool,
    one_key_input: String,
    one_key_locked: bool,
    candidates: CandidateState,
    trad_cand_raw_keys: String,
    cand_page: usize,
    cand_highlight: usize,
    cand_sel_keys: Vec<char>,
    tooltip: String,
    beep: bool,
    committed: String,
    last_committed: String,
    last_committed_raw: String,
    adjacent_prev_raw_text: String,
    last_context_was_ascii_digit: bool,
    state_changed: bool,
}

impl Default for EngineSession {
    fn default() -> Self {
        Self::new()
    }
}

impl EngineSession {
    pub fn new() -> Self {
        Self {
            active_im: String::new(),
            smart: SmartMandarinComposer::default(),
            cantonese: SmartCantoneseComposer::default(),
            pinyin: HanyuPinyinComposer::default(),
            bpmf: BopomofoReadingBuffer::new(KeyboardLayout::Standard),
            generic_keys: Vec::new(),
            generic_raw_keys: Vec::new(),
            english_fallback_keys: String::new(),
            eval_mode: false,
            eval_expr: String::new(),
            one_key_mode: false,
            one_key_input: String::new(),
            one_key_locked: false,
            candidates: CandidateState::None,
            trad_cand_raw_keys: String::new(),
            cand_page: 0,
            cand_highlight: 0,
            cand_sel_keys: "1234567890".chars().collect(),
            tooltip: String::new(),
            beep: false,
            committed: String::new(),
            last_committed: String::new(),
            last_committed_raw: String::new(),
            adjacent_prev_raw_text: String::new(),
            last_context_was_ascii_digit: false,
            state_changed: false,
        }
    }

    pub fn activate(&mut self, rt: &mut EngineRuntime) {
        self.activate_with_reload(rt, true);
    }

    pub fn activate_with_reload(&mut self, rt: &mut EngineRuntime, allow_reload: bool) {
        if allow_reload {
            rt.check_and_reload_config_if_needed(false, false);
        }
        self.last_context_was_ascii_digit = false;
        self.adjacent_prev_raw_text.clear();
        self.sync_active_im(rt);
    }

    pub fn deactivate(&mut self, rt: &mut EngineRuntime) {
        self.clear();
        rt.flush_user_cache();
    }

    pub fn note_passthrough_key(&mut self, key_code: u32, ov_modifiers: u32) {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        // Any intervening host input invalidates adjacent bigram context (while preserving
        // `last_committed` for `repeat_last_commit`).
        self.adjacent_prev_raw_text.clear();
        if ctrl || alt {
            self.last_context_was_ascii_digit = false;
            return;
        }
        if !shift && (b'0' as u32..=b'9' as u32).contains(&key_code) {
            self.last_context_was_ascii_digit = true;
            return;
        }
        if self.last_context_was_ascii_digit
            && matches!(key_code, 44 | 46 | 58) // ',', '.', ':'
        {
            return;
        }
        if (32..=126).contains(&key_code)
            || matches!(
                key_code,
                KEY_BACKSPACE
                    | KEY_DELETE
                    | KEY_RETURN
                    | KEY_ESC
                    | KEY_TAB
                    | KEY_SPACE
                    | KEY_LEFT
                    | KEY_RIGHT
                    | KEY_UP
                    | KEY_DOWN
                    | KEY_HOME
                    | KEY_END
                    | KEY_PAGE_UP
                    | KEY_PAGE_DOWN
            )
        {
            self.last_context_was_ascii_digit = false;
        }
    }

    fn blended_is_ascii_token_mode(&self) -> bool {
        self.active_im == BLENDED_MIXED_ID
            && !self.generic_keys.is_empty()
            && self
                .generic_keys
                .iter()
                .any(|&c| !c.is_ascii_lowercase() && c != '?' && c != '*')
    }

    fn blended_has_only_raw_en_candidate(&self) -> bool {
        match &self.candidates {
            CandidateState::Blended { items, .. } => {
                !items.is_empty() && items.iter().all(|it| it.annotation == "EN")
            }
            _ => true,
        }
    }

    fn blended_should_extend_ascii_token(
        &self,
        ch: char,
        shift: bool,
        caps_lock: bool,
        numlock: bool,
    ) -> bool {
        if self.active_im != BLENDED_MIXED_ID || self.generic_keys.is_empty() || numlock {
            return false;
        }
        let in_token = self.blended_is_ascii_token_mode();
        if !in_token && self.generic_keys.iter().any(|&c| c == '?' || c == '*') {
            return false;
        }
        if in_token {
            if ch.is_ascii_alphanumeric() {
                return true;
            }
            return matches!(
                ch,
                '_' | '@' | '/' | '-' | '.' | ':' | '?' | '=' | '&' | '%' | '+' | '#' | '~'
            );
        }
        if !shift && !caps_lock && ch.is_ascii_digit() {
            if self.blended_has_only_raw_en_candidate() {
                return true;
            }
            let pos = self
                .cand_sel_keys
                .iter()
                .position(|k| *k != ' ' && k.to_ascii_lowercase() == ch);
            return match pos {
                Some(p) => p >= self.current_page_len(),
                None => true,
            };
        }
        if matches!(ch, '_' | '@' | '/') {
            return true;
        }
        if ch == '-' && self.page_count() <= 1 {
            return true;
        }
        if ch == '.' {
            if self.blended_has_only_raw_en_candidate() {
                return true;
            }
            let pat: String = self.generic_keys.iter().collect();
            return pat == "www";
        }
        if ch == ':' {
            let pat: String = self.generic_keys.iter().collect();
            return matches!(pat.as_str(), "http" | "https" | "ftp" | "mailto" | "file");
        }
        false
    }

    fn push_generic_key(&mut self, stored: char, raw_stored: char) {
        self.generic_keys.push(stored);
        self.generic_raw_keys.push(raw_stored);
        debug_assert_eq!(self.generic_keys.len(), self.generic_raw_keys.len());
    }

    fn pop_generic_key(&mut self) {
        self.generic_keys.pop();
        self.generic_raw_keys.pop();
        debug_assert_eq!(self.generic_keys.len(), self.generic_raw_keys.len());
    }

    fn clear_generic_keys(&mut self) {
        self.generic_keys.clear();
        self.generic_raw_keys.clear();
    }

    pub fn clear(&mut self) {
        self.smart.clear();
        self.cantonese.clear();
        self.pinyin.clear();
        self.bpmf.clear();
        self.clear_generic_keys();
        self.english_fallback_keys.clear();
        self.adjacent_prev_raw_text.clear();
        self.last_context_was_ascii_digit = false;
        self.eval_mode = false;
        self.eval_expr.clear();
        self.one_key_mode = false;
        self.one_key_input.clear();
        self.one_key_locked = false;
        self.close_candidates();
        self.tooltip.clear();
        self.beep = false;
        self.committed.clear();
        self.state_changed = true;
    }

    pub fn residue_composing_text(&self, rt: &EngineRuntime) -> String {
        if self.eval_mode {
            return self.eval_expr.clone();
        }
        if self.one_key_mode {
            return String::new();
        }
        let raw = if !self.smart.is_empty() {
            self.smart.full_text()
        } else if !self.cantonese.is_empty() {
            self.cantonese.full_text()
        } else if !self.pinyin.is_empty() {
            let cfg = rt.hanyu_pinyin_config();
            self.pinyin.resolve_full_buffer(
                &rt.lexicon,
                &rt.user_cache,
                cfg.use_dynamic_frequency,
                &cfg.use_encoding,
                EngineRuntime::matches_encoding_filter,
            )
        } else {
            String::new()
        };
        if raw.is_empty() {
            String::new()
        } else {
            rt.convert_output_filters(&raw)
        }
    }

    /// Returns raw typed ASCII rescue text strictly for bare-`Shift` mid-composition toggles
    /// when `CommitRawAsciiOnShiftToggle` is enabled, keeping `residue_composing_text` untouched
    /// for all non-Shift callers (`commit_direct_text`, `Ctrl+\`, `CapsLock`, Floating Bar).
    pub fn shift_toggle_raw_ascii_text(&self, rt: &EngineRuntime) -> String {
        if self.eval_mode {
            return self.eval_expr.clone();
        }
        if self.one_key_mode {
            return String::new();
        }
        if !self.english_fallback_keys.is_empty() {
            return self.english_fallback_keys.clone();
        }
        if !self.cantonese.is_empty() {
            return self
                .cantonese
                .shift_toggle_raw_text(|s| rt.convert_output_filters(s));
        }
        if !self.pinyin.is_empty() {
            return self.pinyin.raw_ascii_text();
        }
        if !self.smart.is_empty() {
            return self
                .smart
                .shift_toggle_raw_text(self.bpmf.raw_keys(), |s| rt.convert_output_filters(s));
        }
        if matches!(self.candidates, CandidateState::Traditional(_))
            && !self.trad_cand_raw_keys.is_empty()
        {
            return self.trad_cand_raw_keys.clone();
        }
        if !self.bpmf.is_empty() {
            return self.bpmf.raw_keys().to_string();
        }
        if !self.generic_raw_keys.is_empty() {
            return self.generic_raw_keys.iter().collect();
        }
        if let CandidateState::Generic {
            live_compose: false,
            query_key,
            ..
        } = &self.candidates
        {
            if !query_key.is_empty() {
                return query_key.clone();
            }
        }
        String::new()
    }

    pub fn is_composing(&self) -> bool {
        !self.smart.is_empty()
            || !self.cantonese.is_empty()
            || !self.pinyin.is_empty()
            || !self.bpmf.is_empty()
            || !self.generic_keys.is_empty()
            || !self.english_fallback_keys.is_empty()
            || self.eval_mode
            || self.one_key_mode
    }

    pub fn is_candidate_visible(&self) -> bool {
        self.candidates.is_visible()
    }

    fn sync_active_im(&mut self, rt: &mut EngineRuntime) {
        let primary = rt.primary_input_method();
        rt.ensure_module_plist_loaded(&primary);
        if self.active_im != primary {
            self.clear();
            self.active_im = primary.clone();
        }
        match primary.as_str() {
            "SmartCantonese" => {
                let cfg = rt.smart_cantonese_config();
                self.cantonese.set_config(
                    cfg.scheme,
                    cfg.fuzzy_lazy_sounds,
                    cfg.buffer_size,
                    cfg.cursor_at_end_of_target_block,
                );
                self.cantonese.set_frequency_and_tone_options(
                    cfg.use_dynamic_frequency,
                    cfg.allow_numeric_tone_input,
                );
                self.cantonese
                    .set_phonological_abbreviations(cfg.enable_phonological_abbreviations);
                self.cantonese.set_mixed_phonological_abbreviations(
                    cfg.enable_mixed_phonological_abbreviations,
                );
            }
            "SmartMandarin" => {
                let cfg = rt.smart_mandarin_config();
                self.smart.max_buffer_len = cfg.buffer_size;
                self.smart.cursor_at_end_of_target_block = cfg.cursor_at_end_of_target_block;
                if self.bpmf.layout() != cfg.layout {
                    self.bpmf.set_layout(cfg.layout);
                }
            }
            "TraditionalMandarin" => {
                let cfg = rt.traditional_mandarin_config();
                if self.bpmf.layout() != cfg.layout {
                    self.bpmf.set_layout(cfg.layout);
                }
            }
            _ => {}
        }
    }

    fn close_candidates(&mut self) {
        self.candidates = CandidateState::None;
        self.trad_cand_raw_keys.clear();
        self.cand_page = 0;
        self.cand_highlight = 0;
    }

    fn per_page(&self) -> usize {
        self.cand_sel_keys.len().max(1)
    }

    fn page_count(&self) -> usize {
        let total = self.candidates.total_len();
        if total == 0 {
            return 0;
        }
        let pp = self.per_page();
        (total + pp - 1) / pp
    }

    fn current_page_len(&self) -> usize {
        let total = self.candidates.total_len();
        let start = self.cand_page * self.per_page();
        total.saturating_sub(start).min(self.per_page())
    }

    fn finalize_commit(&mut self, rt: &EngineRuntime, raw_text: &str) {
        if raw_text.is_empty() {
            return;
        }
        let filtered = rt.convert_output_filters(raw_text);
        self.committed.push_str(&filtered);
        if !filtered.is_empty() {
            self.last_committed = filtered.clone();
            self.last_committed_raw = raw_text.to_string();
            self.adjacent_prev_raw_text = raw_text.to_string();
        }
        self.last_context_was_ascii_digit = false;
        self.state_changed = true;

        // ReverseLookup tooltip if active and not matching current IM
        let tip = rt.compute_reverse_lookup_tooltip(&filtered, &self.active_im);
        if !tip.is_empty() {
            self.tooltip = tip;
        }

        // AssociatedPhrase popup if activated and nothing left in composition
        if rt.is_around_filter_activated(ASSOC_FILTER_ID)
            && !self.is_composing()
            && !self.candidates.is_visible()
        {
            if let Some(last_ch) = raw_text.chars().last() {
                if !last_ch.is_ascii() {
                    let tails = rt.lookup_associated_tails(&last_ch.to_string());
                    if !tails.is_empty() {
                        self.candidates = CandidateState::Associated(tails);
                        // Honest Shift+1..9 badges (`!@#$%^&*(` rendered as `⇧1..⇧9` in CandidateWindow).
                        self.cand_sel_keys = "!@#$%^&*(".chars().collect();
                        self.cand_page = 0;
                        self.cand_highlight = 0;
                    }
                }
            }
        }
    }

    pub fn commit_direct_text(&mut self, rt: &mut EngineRuntime, text: &str) -> StepSnapshot {
        self.sync_active_im(rt);
        self.beep = false;
        self.tooltip.clear();
        self.committed.clear();
        self.state_changed = false;

        if text.is_empty() {
            return self.finalize_step_snapshot(rt, false);
        }
        if self.is_composing() {
            let residue = self.residue_composing_text(rt);
            self.clear();
            if !residue.is_empty() {
                self.committed.push_str(&residue);
            }
        }
        let filtered = rt.convert_output_filters(text);
        self.committed.push_str(&filtered);
        if !filtered.is_empty() {
            self.last_committed = filtered;
            self.last_committed_raw = text.to_string();
            self.adjacent_prev_raw_text = text.to_string();
            self.last_context_was_ascii_digit = false;
        }
        self.state_changed = true;
        self.finalize_step_snapshot(rt, true)
    }

    pub fn repeat_last_commit(&mut self, rt: &mut EngineRuntime) -> StepSnapshot {
        self.sync_active_im(rt);
        self.beep = false;
        self.tooltip.clear();
        self.committed.clear();
        self.state_changed = false;

        if self.is_composing() || self.candidates.is_visible() {
            return self.finalize_step_snapshot(rt, false);
        }
        if self.last_committed.is_empty() {
            self.beep = true;
            self.state_changed = true;
            return self.finalize_step_snapshot(rt, true);
        }
        let text = self.last_committed.clone();
        self.committed.push_str(&text);
        self.adjacent_prev_raw_text = if !self.last_committed_raw.is_empty() {
            self.last_committed_raw.clone()
        } else {
            text
        };
        self.last_context_was_ascii_digit = false;
        self.state_changed = true;
        self.finalize_step_snapshot(rt, true)
    }

    pub fn cancel_candidates(&mut self, rt: &mut EngineRuntime) -> StepSnapshot {
        self.sync_active_im(rt);
        self.beep = false;
        self.tooltip.clear();
        self.committed.clear();
        self.state_changed = false;

        if self.one_key_mode {
            return self.handle_ov_key(rt, KEY_ESC, 0, "");
        }
        if self.candidates.is_visible() {
            let is_generic = matches!(
                self.candidates,
                CandidateState::Generic { .. } | CandidateState::Blended { .. }
            );
            self.close_candidates();
            if is_generic {
                self.clear_generic_keys();
                self.english_fallback_keys.clear();
            }
            self.state_changed = true;
            return self.finalize_step_snapshot(rt, true);
        }
        self.finalize_step_snapshot(rt, false)
    }

    pub fn change_candidate_page(
        &mut self,
        rt: &mut EngineRuntime,
        next_page: bool,
    ) -> StepSnapshot {
        self.handle_ov_key(
            rt,
            if next_page { KEY_PAGE_DOWN } else { KEY_PAGE_UP },
            0,
            "",
        )
    }

    pub fn highlight_candidate_at_global_index(
        &mut self,
        rt: &mut EngineRuntime,
        global_idx: usize,
    ) -> StepSnapshot {
        self.sync_active_im(rt);
        self.beep = false;
        self.tooltip.clear();
        self.committed.clear();
        self.state_changed = false;

        let total = self.candidates.total_len();
        if !self.candidates.is_visible() || global_idx >= total {
            return self.finalize_step_snapshot(rt, false);
        }
        if self.one_key_mode {
            self.one_key_locked = true;
            self.cand_sel_keys = self.one_key_sel_keys();
        }
        self.lock_generic_live_compose_if_any();
        if let CandidateState::Cantonese { focused: f, .. } = &mut self.candidates {
            *f = true;
        }
        if let CandidateState::Pinyin { focused: f, .. } = &mut self.candidates {
            *f = true;
        }
        let pp = self.per_page();
        self.cand_page = global_idx / pp;
        self.cand_highlight = global_idx % pp;
        self.state_changed = true;
        self.finalize_step_snapshot(rt, true)
    }

    pub fn select_candidate_at_page_index(
        &mut self,
        rt: &mut EngineRuntime,
        page_local_idx: usize,
    ) -> StepSnapshot {
        self.sync_active_im(rt);
        self.beep = false;
        self.tooltip.clear();
        self.committed.clear();
        self.state_changed = false;

        if !self.candidates.is_visible() || page_local_idx >= self.current_page_len() {
            return self.finalize_step_snapshot(rt, false);
        }
        let global_idx = self.cand_page * self.per_page() + page_local_idx;
        let ok = self.apply_candidate_index(rt, global_idx);
        self.finalize_step_snapshot(rt, ok)
    }

    fn apply_candidate_index(&mut self, rt: &mut EngineRuntime, global_idx: usize) -> bool {
        let state = std::mem::replace(&mut self.candidates, CandidateState::None);
        self.trad_cand_raw_keys.clear();
        self.cand_page = 0;
        self.cand_highlight = 0;
        match state {
            CandidateState::None => false,
            CandidateState::Smart(choices) => {
                if let Some(choice) = choices.get(global_idx) {
                    let cfg = rt.smart_mandarin_config();
                    self.smart.apply_candidate_choice(
                        choice,
                        cfg.move_cursor_after_selection,
                        &rt.lexicon,
                        &mut rt.user_cache,
                    );
                    self.state_changed = true;
                    true
                } else {
                    false
                }
            }
            CandidateState::Cantonese {
                choices, extra_en, ..
            } => {
                if let Some(choice) = choices.get(global_idx) {
                    let cfg = rt.smart_cantonese_config();
                    if cfg.use_dynamic_frequency
                        && !choice.is_punctuation
                        && !choice.qstring.is_empty()
                    {
                        let db_path = rt.user_phrase_db_path();
                        user_db::record_cantonese_candidate_choice(
                            &db_path,
                            &choice.qstring,
                            &choice.text,
                            &mut rt.user_cache,
                        );
                    }
                    self.cantonese.apply_candidate_choice(
                        choice,
                        cfg.move_cursor_after_selection,
                        &rt.lexicon,
                        &mut rt.user_cache,
                    );
                    if !choice.is_punctuation
                        && !self.cantonese.is_cursor_before_end()
                        && self.cantonese.is_active_clause_all_pinned()
                    {
                        let text = self.cantonese.full_text();
                        self.cantonese.clear();
                        self.finalize_commit(rt, &text);
                        return true;
                    }
                    if !self.cantonese.is_empty() {
                        self.refresh_cantonese_live_candidates(rt, false);
                    }
                    self.state_changed = true;
                    true
                } else if let Some((en_text, _)) =
                    extra_en.get(global_idx.saturating_sub(choices.len()))
                {
                    self.cantonese.clear();
                    self.english_fallback_keys.clear();
                    self.finalize_commit(rt, en_text);
                    true
                } else {
                    false
                }
            }
            CandidateState::Pinyin {
                choices, extra_en, ..
            } => {
                if let Some(choice) = choices.get(global_idx) {
                    let cfg = rt.hanyu_pinyin_config();
                    if cfg.use_dynamic_frequency && !choice.qstring.is_empty() {
                        let db_path = rt.user_phrase_db_path();
                        user_db::record_cantonese_candidate_choice(
                            &db_path,
                            &choice.qstring,
                            &choice.text,
                            &mut rt.user_cache,
                        );
                    }
                    self.pinyin.consume_prefix_bytes(choice.consume_raw_bytes);
                    self.finalize_commit(rt, &choice.text);
                    if !self.pinyin.is_empty() {
                        // Progressive prefix commit: keep remaining Pinyin syllables active.
                        self.refresh_pinyin_live_candidates(rt, false);
                    }
                    self.state_changed = true;
                    true
                } else if let Some((en_text, _)) =
                    extra_en.get(global_idx.saturating_sub(choices.len()))
                {
                    self.pinyin.clear();
                    self.english_fallback_keys.clear();
                    self.finalize_commit(rt, en_text);
                    true
                } else {
                    false
                }
            }
            CandidateState::Traditional(items) => {
                if let Some(ch) = items.get(global_idx) {
                    self.bpmf.clear();
                    self.finalize_commit(rt, ch);
                    true
                } else {
                    false
                }
            }
            CandidateState::Generic {
                items,
                annotations,
                module_id,
                query_key,
                is_wildcard,
                ..
            } => {
                if let Some(ch) = items.get(global_idx) {
                    let is_appended_en = annotations
                        .get(global_idx)
                        .map(|a| !a.is_empty())
                        .unwrap_or(false);
                    let primary_count = if annotations.is_empty() {
                        items.len()
                    } else {
                        annotations
                            .iter()
                            .take(items.len())
                            .filter(|a| a.is_empty())
                            .count()
                    };
                    let is_prefix_gap = !module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
                        && rt
                            .lookup_cin_table(&module_id)
                            .map_or(false, |c| c.lookup_exact(&query_key).is_empty());
                    if !is_wildcard
                        && !is_appended_en
                        && !is_prefix_gap
                        && primary_count > 1
                        && rt.generic_im_config(&module_id).use_dynamic_frequency
                    {
                        let db_path = rt.user_phrase_db_path();
                        user_db::record_generic_candidate_choice(
                            &db_path,
                            &module_id,
                            &query_key,
                            ch,
                            &mut rt.user_cache,
                        );
                    }
                    self.clear_generic_keys();
                    self.finalize_commit(rt, ch);
                    true
                } else {
                    false
                }
            }
            CandidateState::Blended { items, .. } => {
                if let Some(cand) = items.get(global_idx) {
                    if let Some((ref mod_id, ref qk)) = cand.dynamic_key {
                        if rt.blended_mixed_config().use_dynamic_frequency {
                            let db_path = rt.user_phrase_db_path();
                            user_db::record_generic_candidate_choice(
                                &db_path,
                                mod_id,
                                qk,
                                &cand.text,
                                &mut rt.user_cache,
                            );
                        }
                    }
                    self.clear_generic_keys();
                    self.english_fallback_keys.clear();
                    self.finalize_commit(rt, &cand.text);
                    true
                } else {
                    false
                }
            }
            CandidateState::Associated(items) => {
                if let Some(tail) = items.get(global_idx) {
                    self.finalize_commit(rt, tail);
                    true
                } else {
                    false
                }
            }
            CandidateState::OneKey(items) => {
                self.one_key_mode = false;
                self.one_key_input.clear();
                self.one_key_locked = false;
                if let Some((_, commit_val)) = items.get(global_idx) {
                    self.finalize_commit(rt, commit_val);
                    true
                } else {
                    self.state_changed = true;
                    false
                }
            }
        }
    }

    pub fn dismiss_associated_candidates_if_any(
        &mut self,
        rt: &EngineRuntime,
    ) -> Option<StepSnapshot> {
        if matches!(self.candidates, CandidateState::Associated(_)) {
            self.beep = false;
            self.tooltip.clear();
            self.committed.clear();
            self.close_candidates();
            self.state_changed = true;
            Some(self.finalize_step_snapshot(rt, false))
        } else {
            None
        }
    }

    /// Non-mutating key-acceptance probe mirroring `handle_ov_key`'s `handled` result
    /// so Windows TSF `OnTestKeyDown` (`testOnly = true`) never claims a key that
    /// `OnKeyDown` declines (matching original Yahoo! KeyKey `ImeProcessKey` passthrough).
    pub fn test_ov_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        self.sync_active_im(rt);

        if (ov_modifiers & MOD_DIRECT_TEXT) != 0 {
            return true;
        }

        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if self.eval_mode || self.one_key_mode {
            return true;
        }
        if ctrl && !alt && !shift && key_code == b'9' as u32 && !self.is_composing() {
            return true;
        }

        if ctrl
            && alt
            && !self.is_composing()
            && !self.candidates.is_visible()
            && !rt.appearance.repeat_last_commit_text_key.is_empty()
            && (32..=126).contains(&key_code)
        {
            if let Some(target) = rt.appearance.repeat_last_commit_text_key.chars().next() {
                if (key_code as u8 as char).eq_ignore_ascii_case(&target) {
                    return true;
                }
            }
        }

        if !ctrl
            && !alt
            && !self.is_composing()
            && !self.candidates.is_visible()
            && !rt.appearance.one_key_trigger.is_empty()
        {
            let trig_backtick =
                rt.appearance.one_key_trigger == "`" && !shift && key_code == b'`' as u32;
            let trig_tilde = rt.appearance.one_key_trigger == "~"
                && shift
                && (key_code == b'~' as u32 || key_code == b'`' as u32);
            if trig_backtick || trig_tilde {
                let trig_ch = if trig_tilde { '~' } else { '`' };
                if !rt.active_generic_claims_structural_radical(&self.active_im, trig_ch) {
                    return true;
                }
            }
        }

        if self.candidates.is_visible() {
            match &self.candidates {
                CandidateState::Associated(_) => {
                    let horizontal = rt.appearance.horizontal_candidate_panel;
                    if matches!(key_code, KEY_ESC | KEY_PAGE_DOWN | KEY_PAGE_UP)
                        || (!ctrl && !alt && matches!(key_code, KEY_DOWN | KEY_UP))
                        || (!horizontal
                            && !ctrl
                            && !alt
                            && !shift
                            && matches!(key_code, KEY_LEFT | KEY_RIGHT))
                        || (key_code == KEY_SPACE
                            && !ctrl
                            && !alt
                            && !shift
                            && rt.associated_phrase_space_pages()
                            && self.page_count() > 1)
                    {
                        return true;
                    }
                    if shift && !ctrl && !alt && (33..=126).contains(&key_code) {
                        let digit_idx = match key_code as u8 as char {
                            '!' | '1' => Some(0),
                            '@' | '2' => Some(1),
                            '#' | '3' => Some(2),
                            '$' | '4' => Some(3),
                            '%' | '5' => Some(4),
                            '^' | '6' => Some(5),
                            '&' | '7' => Some(6),
                            '*' | '8' => Some(7),
                            '(' | '9' => Some(8),
                            _ => None,
                        };
                        if let Some(idx) = digit_idx {
                            if idx < self.current_page_len() {
                                return true;
                            }
                        }
                    }
                    // Dismisses and falls through to the active IM below.
                }
                CandidateState::Cantonese { focused, .. } => {
                    let is_focused = *focused;
                    if ctrl || alt {
                        if ctrl && !alt && key_code == KEY_BACKSPACE {
                            return true;
                        }
                        // Falls through to SmartCantonese key handling.
                    } else if numlock && (33..=126).contains(&key_code) {
                        let raw_ch = key_code as u8 as char;
                        let ch = raw_ch.to_ascii_lowercase();
                        if !shift
                            && (matches!(raw_ch, '-' | '+')
                                || self
                                    .cand_sel_keys
                                    .iter()
                                    .any(|k| *k != ' ' && k.to_ascii_lowercase() == ch))
                        {
                            return true;
                        }
                        if is_focused {
                            return true;
                        }
                        // Falls through to SmartCantonese key handling.
                    } else {
                        match key_code {
                            KEY_RETURN if shift => return true,
                            KEY_SPACE | KEY_PAGE_DOWN | KEY_PAGE_UP | KEY_DOWN | KEY_UP => {
                                return true;
                            }
                            KEY_RIGHT | KEY_LEFT if is_focused && !shift => return true,
                            KEY_ESC | KEY_RETURN | KEY_TAB if is_focused => return true,
                            KEY_DELETE if is_focused => {
                                return true;
                            }
                            KEY_ESC | KEY_RETURN | KEY_LEFT | KEY_RIGHT | KEY_HOME | KEY_END
                            | KEY_TAB | KEY_DELETE | KEY_BACKSPACE => {
                                // Falls through to SmartCantonese key handling.
                            }
                            c if (33..=126).contains(&c) => return true,
                            _ if is_focused => return true,
                            _ => {}
                        }
                    }
                }
                CandidateState::Pinyin { focused, .. } => {
                    let is_focused = *focused;
                    if ctrl || alt {
                        if ctrl && !alt && key_code == KEY_BACKSPACE {
                            return true;
                        }
                    } else if numlock && (33..=126).contains(&key_code) {
                        let raw_ch = key_code as u8 as char;
                        let ch = raw_ch.to_ascii_lowercase();
                        if !shift
                            && (matches!(raw_ch, '-' | '+')
                                || self
                                    .cand_sel_keys
                                    .iter()
                                    .any(|k| *k != ' ' && k.to_ascii_lowercase() == ch))
                        {
                            return true;
                        }
                        if is_focused {
                            return true;
                        }
                    } else {
                        match key_code {
                            KEY_SPACE | KEY_PAGE_DOWN | KEY_PAGE_UP | KEY_DOWN | KEY_UP
                            | KEY_TAB | KEY_RETURN | KEY_ESC => return true,
                            KEY_RIGHT | KEY_LEFT | KEY_DELETE if is_focused => return true,
                            KEY_BACKSPACE => {}
                            c if (33..=126).contains(&c) => return true,
                            _ if is_focused => return true,
                            _ => {}
                        }
                    }
                }
                CandidateState::Smart(_)
                | CandidateState::Traditional(_)
                | CandidateState::Generic { .. }
                | CandidateState::Blended { .. }
                | CandidateState::OneKey(_) => return true,
                CandidateState::None => {}
            }
        }

        if !self.english_fallback_keys.is_empty() {
            return self.test_english_fallback_key(key_code, ov_modifiers);
        }

        let active = self.active_im.clone();
        match active.as_str() {
            "SmartCantonese" => self.test_smart_cantonese_key(rt, key_code, ov_modifiers),
            "HanyuPinyin" => self.test_hanyu_pinyin_key(rt, key_code, ov_modifiers),
            "SmartMandarin" => self.test_smart_mandarin_key(rt, key_code, ov_modifiers),
            "TraditionalMandarin" => self.test_traditional_mandarin_key(rt, key_code, ov_modifiers),
            BLENDED_MIXED_ID => self.test_blended_mixed_key(rt, key_code, ov_modifiers),
            _ => self.test_generic_cin_key(rt, &active, key_code, ov_modifiers),
        }
    }

    fn test_english_fallback_key(&self, key_code: u32, ov_modifiers: u32) -> bool {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        if ctrl || alt {
            return !self.english_fallback_keys.is_empty();
        }
        matches!(
            key_code,
            KEY_BACKSPACE
                | KEY_ESC
                | KEY_RETURN
                | KEY_SPACE
                | KEY_TAB
                | KEY_DOWN
                | KEY_UP
                | KEY_LEFT
                | KEY_RIGHT
                | KEY_PAGE_DOWN
                | KEY_PAGE_UP
        ) || (33..=126).contains(&key_code)
            || !self.english_fallback_keys.is_empty()
    }

    fn test_blended_mixed_key(
        &self,
        rt: &EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        if !self.generic_keys.is_empty() {
            return true;
        }
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if matches!(key_code, KEY_BACKSPACE | KEY_ESC | KEY_SPACE | KEY_RETURN) {
            return false;
        }
        if ctrl || alt || !(33..=126).contains(&key_code) {
            return false;
        }
        let ch = key_code as u8 as char;
        if numlock {
            return false;
        }
        if (shift || caps_lock) && ch.is_ascii_alphabetic() {
            return true;
        }
        if !shift && !caps_lock && ch.is_ascii_lowercase() {
            return true;
        }
        if self.last_context_was_ascii_digit && matches!(ch, '.' | ',' | ':') {
            return false;
        }
        let cfg = rt.blended_mixed_config();
        let cj_cfg = rt.generic_im_config(cfg.cangjie_module_id());
        Self::generic_punctuation_for_key(rt, &cj_cfg, ch).is_some()
    }

    /// Resolves direct English letter case when `MOD_SHIFT` or `MOD_CAPSLOCK` is active on an ASCII
    /// alphabetic key (`!ctrl && !alt && !numlock`):
    /// - `caps_lock && !shift` -> always uppercase `'A'..'Z'`
    /// - `!caps_lock && shift` -> uppercase if `shift_always_upper`, else classic KeyKey lowercase
    /// - `caps_lock && shift`  -> lowercase if `shift_always_upper` (standard Shift^CapsLock),
    ///                            else uppercase (classic `OVIMGeneric.cpp` / `RPCService.cpp`)
    fn resolve_direct_alpha_case(
        ch: char,
        shift: bool,
        caps_lock: bool,
        shift_always_upper: bool,
    ) -> char {
        if caps_lock && !shift {
            ch.to_ascii_uppercase()
        } else if caps_lock && shift {
            if shift_always_upper {
                ch.to_ascii_lowercase()
            } else {
                ch.to_ascii_uppercase()
            }
        } else if shift_always_upper {
            ch.to_ascii_uppercase()
        } else {
            ch.to_ascii_lowercase()
        }
    }

    fn test_smart_cantonese_key(
        &self,
        rt: &EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if ctrl && !alt && matches!(key_code, 48 | 49) {
            return rt.lexicon.has_unigrams("_punctuation_list")
                && !rt.lexicon.find_unigrams("_punctuation_list").is_empty();
        }
        if ctrl && !alt && !shift && (50..=54).contains(&key_code) && !self.cantonese.is_empty() {
            return true;
        }
        match key_code {
            KEY_BACKSPACE | KEY_DELETE => return !self.cantonese.is_empty(),
            KEY_ESC | KEY_RETURN => {
                return self.cantonese.is_marking() || !self.cantonese.is_empty();
            }
            KEY_TAB if !ctrl && !alt => return !self.cantonese.is_empty(),
            KEY_LEFT | KEY_RIGHT | KEY_HOME | KEY_END | KEY_DOWN | KEY_SPACE => {
                return !self.cantonese.is_empty();
            }
            _ => {}
        }
        if !(33..=126).contains(&key_code) {
            return self.is_composing();
        }
        let ch = key_code as u8 as char;
        if numlock && !ctrl && !alt {
            return !self.cantonese.is_empty();
        }
        if (shift || caps_lock) && !ctrl && !alt && ch.is_ascii_alphabetic() {
            return true;
        }
        if !ctrl && !alt && !shift && !caps_lock && ch.is_ascii_lowercase() {
            return true;
        }
        if !ctrl && !alt && !shift && ch == '\'' && !self.cantonese.is_empty() {
            return true;
        }
        if !ctrl && !alt && !shift && ch.is_ascii_digit() {
            let cfg = rt.smart_cantonese_config();
            if cfg.allow_numeric_tone_input && self.cantonese.can_accept_tone_digit(ch) {
                return true;
            }
            return !self.cantonese.is_empty();
        }
        if ctrl {
            return self
                .resolve_smart_punctuation_key(rt, KeyboardLayout::Standard, ch, true, alt)
                .is_some()
                || self.is_composing();
        }
        if !alt {
            let cfg = rt.smart_cantonese_config();
            if !cfg.use_override_table.is_empty() {
                if let Some(ov) = rt.lookup_cin_table(&cfg.use_override_table) {
                    let ov_items = ov.lookup_exact(&ch.to_string());
                    return !ov_items.is_empty() || !self.cantonese.is_empty();
                }
            }
            let has_fw_punct = matches!(
                ch,
                ',' | '.'
                    | ';'
                    | ':'
                    | '?'
                    | '!'
                    | '('
                    | ')'
                    | '['
                    | ']'
                    | '{'
                    | '}'
                    | '<'
                    | '>'
                    | '\\'
            );
            if has_fw_punct
                || self
                    .resolve_smart_punctuation_key(rt, KeyboardLayout::Standard, ch, false, false)
                    .is_some()
            {
                return true;
            }
            return !self.cantonese.is_empty();
        }
        self.is_composing()
    }

    fn test_hanyu_pinyin_key(
        &self,
        rt: &EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if ctrl && !alt && matches!(key_code, 48 | 49) {
            return rt.lexicon.has_unigrams("_punctuation_list")
                && !rt.lexicon.find_unigrams("_punctuation_list").is_empty();
        }
        match key_code {
            KEY_BACKSPACE | KEY_ESC | KEY_RETURN | KEY_SPACE | KEY_TAB | KEY_DOWN | KEY_UP
            | KEY_PAGE_DOWN | KEY_PAGE_UP => {
                return !self.pinyin.is_empty();
            }
            KEY_LEFT | KEY_RIGHT | KEY_HOME | KEY_END | KEY_DELETE => {
                return !self.pinyin.is_empty();
            }
            _ => {}
        }
        if !(33..=126).contains(&key_code) {
            return !self.pinyin.is_empty();
        }
        let ch = key_code as u8 as char;
        if numlock && !ctrl && !alt {
            return !self.pinyin.is_empty();
        }
        if (shift || caps_lock) && !ctrl && !alt && ch.is_ascii_alphabetic() {
            return true;
        }
        if !ctrl && !alt && !shift && !caps_lock && ch.is_ascii_lowercase() {
            return true;
        }
        if !ctrl && !alt && !shift && ch == '\'' && !self.pinyin.is_empty() {
            return true;
        }
        if !ctrl && !alt && !shift && ch.is_ascii_digit() {
            return !self.pinyin.is_empty();
        }
        if ctrl {
            return self
                .resolve_smart_punctuation_key(rt, KeyboardLayout::Standard, ch, true, alt)
                .is_some()
                || !self.pinyin.is_empty();
        }
        if !alt {
            let cfg = rt.hanyu_pinyin_config();
            if Self::pinyin_punctuation_for_key(rt, &cfg, ch).is_some() {
                return true;
            }
            return !self.pinyin.is_empty();
        }
        !self.pinyin.is_empty()
    }

    fn test_smart_mandarin_key(
        &self,
        rt: &EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.smart_mandarin_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if ctrl && !alt && matches!(key_code, 48 | 49) {
            return self.bpmf.is_empty()
                && rt.lexicon.has_unigrams("_punctuation_list")
                && !rt.lexicon.find_unigrams("_punctuation_list").is_empty();
        }
        if ctrl && !alt && !shift && (50..=54).contains(&key_code) && !self.smart.is_empty() {
            return true;
        }
        match key_code {
            KEY_BACKSPACE | KEY_DELETE => return !self.bpmf.is_empty() || !self.smart.is_empty(),
            KEY_ESC | KEY_RETURN => {
                return !self.bpmf.is_empty() || self.smart.is_marking() || !self.smart.is_empty();
            }
            KEY_TAB if !ctrl && !alt => return !self.bpmf.is_empty() || !self.smart.is_empty(),
            KEY_LEFT | KEY_RIGHT | KEY_DOWN | KEY_SPACE => {
                return !self.bpmf.is_empty() || !self.smart.is_empty();
            }
            KEY_HOME | KEY_END => return !self.smart.is_empty(),
            _ => {}
        }
        if !(33..=126).contains(&key_code) {
            return self.is_composing();
        }
        let ch = key_code as u8 as char;
        if numlock && !ctrl && !alt {
            return !self.bpmf.is_empty() || !self.smart.is_empty();
        }
        if !ctrl
            && !alt
            && !shift
            && !caps_lock
            && cfg.layout == KeyboardLayout::Hsu
            && ch == 'q'
            && self.bpmf.is_empty()
            && !self.smart.is_empty()
        {
            return true;
        }
        if ctrl || shift {
            if self
                .resolve_smart_punctuation_key(rt, cfg.layout, ch, ctrl, alt)
                .is_some()
            {
                return true;
            }
            if shift && !ctrl && !alt && ch.is_ascii_alphabetic() {
                return true;
            }
            return self.is_composing();
        }
        if !ctrl && !alt && caps_lock && ch.is_ascii_alphabetic() {
            return true;
        }
        if !ctrl && !alt && self.bpmf.is_valid_key(ch) {
            return true;
        }
        if !ctrl && !alt {
            if self
                .resolve_smart_punctuation_key(rt, cfg.layout, ch, false, false)
                .is_some()
            {
                return true;
            }
            if self.bpmf.is_empty() {
                return !self.smart.is_empty();
            }
        }
        self.is_composing()
    }

    fn test_traditional_mandarin_key(
        &self,
        rt: &EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        if !self.bpmf.is_empty() {
            return true;
        }
        let cfg = rt.traditional_mandarin_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if matches!(key_code, KEY_BACKSPACE | KEY_ESC | KEY_SPACE | KEY_RETURN) {
            return false;
        }
        if ctrl && !alt && matches!(key_code, 48 | 49) {
            return !rt.lexicon.find_unigrams("_punctuation_list").is_empty()
                || !rt.lexicon.find_bpmf_chars("_punctuation_list").is_empty();
        }
        if !(33..=126).contains(&key_code) {
            return false;
        }
        let ch = key_code as u8 as char;
        if numlock && !ctrl && !alt {
            return false;
        }
        if shift || ctrl {
            if let Some(punct_q) = self.resolve_smart_punctuation_key(rt, cfg.layout, ch, ctrl, alt)
            {
                return !rt.lexicon.find_unigrams(&punct_q).is_empty()
                    || !rt.lexicon.find_bpmf_chars(&punct_q).is_empty();
            }
            if shift && !ctrl && !alt && ch.is_ascii_alphabetic() {
                return true;
            }
            return false;
        }
        if !ctrl && !alt && caps_lock && ch.is_ascii_alphabetic() {
            return true;
        }
        if !ctrl && !alt && self.bpmf.is_valid_key(ch) {
            return true;
        }
        if !ctrl && !alt && !shift {
            if let Some(punct_q) =
                self.resolve_smart_punctuation_key(rt, cfg.layout, ch, false, false)
            {
                return !rt.lexicon.find_unigrams(&punct_q).is_empty()
                    || !rt.lexicon.find_bpmf_chars(&punct_q).is_empty();
            }
        }
        false
    }

    fn test_generic_cin_key(
        &self,
        rt: &EngineRuntime,
        module_id: &str,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let Some(cin) = rt.lookup_cin_table(module_id) else {
            return false;
        };
        if !self.generic_keys.is_empty() {
            return true;
        }
        let cfg = rt.generic_im_config(module_id);
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if matches!(key_code, KEY_BACKSPACE | KEY_ESC | KEY_SPACE | KEY_RETURN) {
            return false;
        }
        if ctrl || alt || !(33..=126).contains(&key_code) {
            return false;
        }
        let ch = key_code as u8 as char;
        if numlock && !ctrl && !alt {
            return EngineRuntime::map_stroke5_numpad_key(module_id, &cfg, ch).is_some();
        }
        if ((shift && !cin.case_sensitive) || caps_lock) && ch.is_ascii_alphabetic() {
            return true;
        }
        let is_structural_radical =
            cin.is_structural_radical_key(ch, cfg.match_one_char, cfg.match_zero_or_more_char);
        if !is_structural_radical && !cfg.use_override_table.is_empty() {
            if let Some(ov) = rt.lookup_cin_table(&cfg.use_override_table) {
                if !ov.lookup_exact(&ch.to_string()).is_empty() {
                    return true;
                }
            }
        }
        let allow_key = !shift || !ch.is_ascii_alphabetic() || cin.case_sensitive;
        let is_wc_key = Some(ch) == cfg.match_one_char
            || Some(ch) == cfg.match_zero_or_more_char
            || EngineRuntime::is_stroke5_wildcard_alias(
                module_id,
                ch,
                cfg.match_zero_or_more_char,
                cfg.use_uiojkl_stroke_keys,
            );
        let norm_digit_ch = if cin.case_sensitive {
            ch
        } else {
            ch.to_ascii_lowercase()
        };
        let is_unused_digit_key = ch.is_ascii_digit()
            && !is_wc_key
            && !cin.has_key_with_prefix(&norm_digit_ch.to_string());
        let is_idle_punct_wildcard = Some(ch) == cfg.match_one_char
            && !cin.keynames.contains_key(&ch.to_string())
            && !cin.keynames.contains_key(&ch.to_ascii_lowercase().to_string())
            && Self::generic_chinese_punctuation(ch).is_some();
        if allow_key
            && !is_idle_punct_wildcard
            && !is_unused_digit_key
            && cin.is_valid_key_stroke5_aware(
                ch,
                cfg.match_one_char,
                cfg.match_zero_or_more_char,
                cfg.use_uiojkl_stroke_keys,
            )
        {
            return true;
        }
        if rt.is_english_translation_enabled()
            && !numlock
            && !shift
            && !caps_lock
            && ch.is_ascii_lowercase()
            && module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
        {
            return true;
        }
        Self::generic_punctuation_for_key(rt, &cfg, ch).is_some()
    }

    pub fn handle_ov_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
        direct_text: &str,
    ) -> StepSnapshot {
        self.sync_active_im(rt);
        self.beep = false;
        self.tooltip.clear();
        self.committed.clear();
        self.state_changed = false;

        if (ov_modifiers & MOD_DIRECT_TEXT) != 0 && !direct_text.is_empty() {
            return self.commit_direct_text(rt, direct_text);
        }

        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;

        // Evaluator around-filter (`Ctrl+9` toggles simple arithmetic expression mode)
        if self.eval_mode {
            let handled = self.handle_evaluator_key(rt, key_code);
            return self.finalize_step_snapshot(rt, handled);
        }
        if self.one_key_mode {
            let handled = self.handle_one_key(rt, key_code, ov_modifiers);
            return self.finalize_step_snapshot(rt, handled);
        }
        if ctrl && !alt && !shift && key_code == b'9' as u32 && !self.is_composing() {
            self.eval_mode = true;
            self.eval_expr.clear();
            self.tooltip.clear();
            self.state_changed = true;
            return self.finalize_step_snapshot(rt, true);
        }

        // RepeatLastCommitTextKey (`Ctrl+Alt+<key>`, opt-in, default disabled) when idle
        if ctrl
            && alt
            && !self.is_composing()
            && !self.candidates.is_visible()
            && !rt.appearance.repeat_last_commit_text_key.is_empty()
            && (32..=126).contains(&key_code)
        {
            if let Some(target) = rt.appearance.repeat_last_commit_text_key.chars().next() {
                if (key_code as u8 as char).eq_ignore_ascii_case(&target) {
                    return self.repeat_last_commit(rt);
                }
            }
        }

        // Offline-first `一點通` (`OneKey`, disabled by default; opt-in via OneKeyTriggerKey) when idle
        if !ctrl
            && !alt
            && !self.is_composing()
            && !self.candidates.is_visible()
            && !rt.appearance.one_key_trigger.is_empty()
        {
            let trig_backtick =
                rt.appearance.one_key_trigger == "`" && !shift && key_code == b'`' as u32;
            let trig_tilde = rt.appearance.one_key_trigger == "~"
                && shift
                && (key_code == b'~' as u32 || key_code == b'`' as u32);
            if trig_backtick || trig_tilde {
                let trig_ch = if trig_tilde { '~' } else { '`' };
                if !rt.active_generic_claims_structural_radical(&self.active_im, trig_ch) {
                    self.one_key_mode = true;
                    self.one_key_input.clear();
                    self.one_key_locked = false;
                    self.refresh_one_key_candidates(rt);
                    self.state_changed = true;
                    return self.finalize_step_snapshot(rt, true);
                }
            }
        }

        // Handle active candidate panel first (except live ComposeWhileTyping radical keys)
        if self.candidates.is_visible() {
            if let Some(handled) = self.handle_candidate_panel_key(rt, key_code, ov_modifiers) {
                if rt.user_cache.dirty_bigrams.len() >= 128
                    || rt.user_cache.dirty_overrides.len() >= 128
                {
                    let db_path = rt.user_phrase_db_path();
                    if !db_path.as_os_str().is_empty() {
                        let _ = user_db::flush_or_reload_user_cache_with_timeout(
                            &db_path,
                            &mut rt.user_cache,
                            25,
                        );
                    }
                }
                return self.finalize_step_snapshot(rt, handled);
            }
        }

        if !self.english_fallback_keys.is_empty() {
            let handled = self.handle_english_fallback_key(rt, key_code, ov_modifiers);
            let handled = handled || !self.committed.is_empty();
            return self.finalize_step_snapshot(rt, handled);
        }

        let active = self.active_im.clone();
        let handled = match active.as_str() {
            "SmartCantonese" => self.handle_smart_cantonese_key(rt, key_code, ov_modifiers),
            "HanyuPinyin" => self.handle_hanyu_pinyin_key(rt, key_code, ov_modifiers),
            "SmartMandarin" => self.handle_smart_mandarin_key(rt, key_code, ov_modifiers),
            "TraditionalMandarin" => {
                self.handle_traditional_mandarin_key(rt, key_code, ov_modifiers)
            }
            BLENDED_MIXED_ID => self.handle_blended_mixed_key(rt, key_code, ov_modifiers),
            _ => self.handle_generic_cin_key(rt, &active, key_code, ov_modifiers),
        };
        let handled = handled || !self.committed.is_empty();
        if !handled {
            self.note_passthrough_key(key_code, ov_modifiers);
        }
        if rt.user_cache.dirty_bigrams.len() >= 128 || rt.user_cache.dirty_overrides.len() >= 128 {
            let db_path = rt.user_phrase_db_path();
            if !db_path.as_os_str().is_empty() {
                let _ = user_db::flush_or_reload_user_cache_with_timeout(
                    &db_path,
                    &mut rt.user_cache,
                    25,
                );
            }
        }
        self.finalize_step_snapshot(rt, handled)
    }

    fn handle_evaluator_key(&mut self, rt: &EngineRuntime, key_code: u32) -> bool {
        match key_code {
            KEY_ESC => {
                self.eval_mode = false;
                self.eval_expr.clear();
                self.state_changed = true;
                true
            }
            KEY_BACKSPACE => {
                self.eval_expr.pop();
                self.state_changed = true;
                true
            }
            KEY_RETURN | KEY_SPACE => {
                let expr = self.eval_expr.trim().to_string();
                self.eval_mode = false;
                self.eval_expr.clear();
                if let Some(val) = eval_simple_arithmetic(&expr) {
                    let s = if (val.fract()).abs() < 1e-9 {
                        format!("{}", val.round() as i64)
                    } else {
                        format!("{val}")
                    };
                    self.finalize_commit(rt, &s);
                } else {
                    self.beep = true;
                }
                self.state_changed = true;
                true
            }
            c if (32..=126).contains(&c) => {
                let ch = c as u8 as char;
                if matches!(ch, '0'..='9' | '+' | '-' | '*' | '/' | '.' | '(' | ')') {
                    self.eval_expr.push(ch);
                    self.state_changed = true;
                    true
                } else {
                    self.beep = true;
                    true
                }
            }
            _ => true,
        }
    }

    fn handle_one_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;
        let trigger = if rt.appearance.one_key_trigger.is_empty() {
            "`"
        } else {
            rt.appearance.one_key_trigger.as_str()
        };

        // Double-trigger passthrough (`` `` `` -> literal `` ` ``, `~~` -> literal `~`)
        if !ctrl
            && !alt
            && self.one_key_input.is_empty()
            && !self.one_key_locked
            && (32..=126).contains(&key_code)
        {
            let ch_s = (key_code as u8 as char).to_string();
            if ch_s == trigger {
                self.one_key_mode = false;
                self.one_key_input.clear();
                self.one_key_locked = false;
                self.close_candidates();
                self.finalize_commit(rt, trigger);
                return true;
            }
        }

        let pc = self.page_count().max(1);
        let cur_len = self.current_page_len().max(1);

        match key_code {
            KEY_ESC => {
                self.one_key_mode = false;
                self.one_key_input.clear();
                self.one_key_locked = false;
                self.close_candidates();
                self.state_changed = true;
                true
            }
            KEY_BACKSPACE => {
                if self.one_key_locked {
                    self.one_key_locked = false;
                    self.refresh_one_key_candidates(rt);
                } else if self.one_key_input.pop().is_some() {
                    self.refresh_one_key_candidates(rt);
                } else {
                    self.one_key_mode = false;
                    self.close_candidates();
                }
                self.state_changed = true;
                true
            }
            KEY_RETURN => {
                if self.candidates.total_len() > 0 {
                    let global = self.cand_page * self.per_page() + self.cand_highlight;
                    return self.apply_candidate_index(rt, global);
                }
                self.beep = true;
                self.state_changed = true;
                true
            }
            KEY_SPACE => {
                let total = self.candidates.total_len();
                if total == 0 {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                if !self.one_key_locked && total > 1 && !self.one_key_input.is_empty() {
                    self.one_key_locked = true;
                    self.cand_sel_keys = self.one_key_sel_keys();
                    self.tooltip.clear();
                    self.state_changed = true;
                    return true;
                }
                let global = self.cand_page * self.per_page() + self.cand_highlight;
                self.apply_candidate_index(rt, global)
            }
            KEY_DOWN => {
                if self.candidates.total_len() > 0 {
                    self.one_key_locked = true;
                    self.cand_sel_keys = self.one_key_sel_keys();
                    if self.cand_highlight + 1 < cur_len {
                        self.cand_highlight += 1;
                    } else {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                    }
                    self.state_changed = true;
                }
                true
            }
            KEY_UP => {
                if self.candidates.total_len() > 0 {
                    self.one_key_locked = true;
                    self.cand_sel_keys = self.one_key_sel_keys();
                    if self.cand_highlight > 0 {
                        self.cand_highlight -= 1;
                    } else {
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                        self.cand_highlight = self.current_page_len().saturating_sub(1);
                    }
                    self.state_changed = true;
                }
                true
            }
            KEY_PAGE_DOWN | KEY_RIGHT | KEY_TAB => {
                if self.candidates.total_len() > 0 {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                }
                true
            }
            KEY_PAGE_UP | KEY_LEFT => {
                if self.candidates.total_len() > 0 {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                }
                true
            }
            c if !ctrl && !alt && (33..=126).contains(&c) => {
                let ch = c as u8 as char;
                // Physical Numpad `+` / `-` pages multi-page OneKey candidate lists while preserving
                // both leading-`=` (`=1+2`) and direct leading-`=`-free (`1+2`, `10-3`, `-5+8`) calculator input.
                let is_math_prefix = self.one_key_input.starts_with('=')
                    || (!self.one_key_input.is_empty()
                        && self.one_key_input.chars().all(|k| {
                            k.is_ascii_digit()
                                || matches!(k, '+' | '-' | '*' | '/' | '.' | '(' | ')' | ' ')
                        }));
                if numlock
                    && !shift
                    && matches!(ch, '+' | '-')
                    && self.candidates.total_len() > 0
                    && (self.one_key_locked
                        || (!self.one_key_input.is_empty() && !is_math_prefix))
                {
                    if ch == '+' {
                        self.cand_page = (self.cand_page + 1) % pc;
                    } else {
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                    }
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
                let direct_digit_pick = self.one_key_locked
                    || self.one_key_input.eq_ignore_ascii_case("d")
                    || self.one_key_input.eq_ignore_ascii_case("t");
                if direct_digit_pick && ('1'..='9').contains(&ch) {
                    let pos = (ch as u8 - b'1') as usize;
                    if pos < self.current_page_len() {
                        let global = self.cand_page * self.per_page() + pos;
                        return self.apply_candidate_index(rt, global);
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                if self.one_key_input.len() < 48 {
                    self.one_key_locked = false;
                    self.one_key_input.push(ch);
                    self.refresh_one_key_candidates(rt);
                    self.state_changed = true;
                } else {
                    self.beep = true;
                }
                true
            }
            _ => true,
        }
    }

    fn refresh_one_key_candidates(&mut self, rt: &EngineRuntime) {
        let q = self.one_key_input.trim();
        let mut items: Vec<(String, String)> = Vec::new();

        let (year, month, day, hour, minute, second) = win_ffi::local_date_time();
        let iso_date = format!("{year:04}-{month:02}-{day:02}");
        let hk_date = format!("{day:02}/{month:02}/{year:04}");
        let cjk_date = format!("{year:04}年{month}月{day}日");
        let slash_date = format!("{year:04}/{month:02}/{day:02}");
        let date_time = format!("{year:04}-{month:02}-{day:02} {hour:02}:{minute:02}");
        let time_str = format!("{hour:02}:{minute:02}:{second:02}");

        let ui_loc = UiLocale::from_tag(&rt.locale);
        if q.is_empty() {
            items.push((
                format!("{iso_date}  ({})", ui_loc.pick("今日日期", "今日日期", "Today")),
                iso_date,
            ));
            items.push((
                format!(
                    "{hk_date}  ({})",
                    ui_loc.pick("港式 DD/MM/YYYY", "港式 DD/MM/YYYY", "HK DD/MM/YYYY")
                ),
                hk_date,
            ));
            items.push((cjk_date.clone(), cjk_date));
            items.push((
                format!(
                    "{time_str}  ({})",
                    ui_loc.pick("現在時間", "当前时间", "Current Time")
                ),
                time_str,
            ));
            items.push((date_time.clone(), date_time));
            items.push((
                format!(
                    "‘  ({})",
                    ui_loc.pick("全形左單引號", "全角左单引号", "Left Single Quote")
                ),
                "‘".to_string(),
            ));
        } else if q.eq_ignore_ascii_case("d") {
            items.push((iso_date.clone(), iso_date));
            items.push((hk_date.clone(), hk_date));
            items.push((cjk_date.clone(), cjk_date));
            items.push((slash_date.clone(), slash_date));
            items.push((date_time.clone(), date_time));
        } else if q.eq_ignore_ascii_case("t") {
            let hhmm = format!("{hour:02}:{minute:02}");
            items.push((hhmm.clone(), hhmm));
            items.push((time_str.clone(), time_str));
            items.push((date_time.clone(), date_time));
        } else if q.chars().all(|c| c.is_ascii_digit() || c == '.') && q.chars().any(|c| c.is_ascii_digit()) {
            items = format_chinese_numerals(q);
        } else if q.starts_with('=') {
            let expr = q.strip_prefix('=').unwrap_or(q).trim();
            if let Some(val) = eval_simple_arithmetic(expr) {
                let res_str = if val.fract().abs() < 1e-9 {
                    format!("{}", val.round() as i64)
                } else {
                    format!("{val}")
                };
                items.push((res_str.clone(), res_str.clone()));
                let eq = format!("{expr}={res_str}");
                items.push((eq.clone(), eq));
                if val >= 0.0 && val.fract().abs() < 1e-9 && val <= 999_999_999_999.0 {
                    let int_s = format!("{}", val.round() as u64);
                    if let Some((fin_disp, fin_val)) = format_chinese_numerals(&int_s).into_iter().next() {
                        items.push((fin_disp, fin_val));
                    }
                }
            }
        } else if (q.starts_with('u') || q.starts_with('U')) && q.len() >= 2 {
            let hex_raw = &q[1..];
            let hex = hex_raw.strip_prefix('+').unwrap_or(hex_raw);
            if !hex.is_empty() && hex.len() <= 6 && hex.chars().all(|c| c.is_ascii_hexdigit()) {
                if let Ok(cp) = u32::from_str_radix(hex, 16) {
                    if cp >= 0x20 {
                        if let Some(ch) = char::from_u32(cp) {
                            let s = ch.to_string();
                            items.push((format!("{s}  (U+{cp:04X})"), s));
                        }
                    }
                }
            }
        } else if (q.starts_with('y') || q.starts_with('Y')) && q.len() >= 2 {
            let canto_q = &q[1..];
            let cfg = rt.smart_cantonese_config();
            let mut probe_schemes = vec![cfg.scheme];
            for alt_sc in [
                CantoneseScheme::NewYale,
                CantoneseScheme::Yale,
                CantoneseScheme::SidneyLau,
                CantoneseScheme::EduHK,
                CantoneseScheme::Jyutping,
            ] {
                if !probe_schemes.contains(&alt_sc) {
                    probe_schemes.push(alt_sc);
                }
            }
            let mut found_texts: Vec<String> = Vec::new();
            for sc in probe_schemes {
                let mut probe = SmartCantoneseComposer::new(
                    sc,
                    cfg.fuzzy_lazy_sounds,
                    24,
                    true,
                );
                probe.set_phonological_abbreviations(false);
                probe.set_mixed_phonological_abbreviations(false);
                for ch in canto_q.chars() {
                    if ch.is_ascii_alphanumeric() || ch == '\'' {
                        probe.insert_key_char(ch, &rt.lexicon, &rt.user_cache);
                    }
                }
                let decoded = probe.full_text();
                if !decoded.is_empty() && !probe.has_incomplete_tail() && !found_texts.contains(&decoded) {
                    found_texts.push(decoded);
                }
                for cand in probe.collect_candidates(&rt.lexicon, &rt.user_cache) {
                    if !cand.text.is_empty() && !found_texts.contains(&cand.text) {
                        found_texts.push(cand.text);
                        if found_texts.len() >= 18 {
                            break;
                        }
                    }
                }
                if !found_texts.is_empty() {
                    break;
                }
            }
            let cj5 = rt.lookup_cin_table("Generic-cj5-hk-cin");
            let cj3 = rt.lookup_cin_table("Generic-cj-cin");
            let st5 = rt.lookup_cin_table("Generic-stroke5-cin");
            let lbl_yale = ui_loc.pick("耶魯", "耶鲁", "Yale");
            let lbl_jp = ui_loc.pick("粵拼", "粤拼", "Jyutping");
            let lbl_cj = ui_loc.pick("倉頡", "仓颉", "Cangjie");
            let lbl_st5 = ui_loc.pick("五筆畫", "五笔画", "5-Stroke");
            let lbl_canto = ui_loc.pick("粵語", "粤语", "Cantonese");
            for cand_text in found_texts.into_iter().take(18) {
                let mut meta = Vec::new();
                let mut jp_meta: Option<String> = None;
                if cand_text.chars().count() == 1 {
                    let rds = cantonese::lookup_cantonese_readings(&rt.lexicon, &cand_text);
                    if !rds.is_empty() {
                        meta.push(format!("{lbl_yale}:{}", cantonese::format_reverse_lookup_yale(&rds[..rds.len().min(2)])));
                        jp_meta = Some(format!("{lbl_jp}:{}", cantonese::format_reverse_lookup_jyutping(&rds[..rds.len().min(2)])));
                    }
                } else {
                    let mut yale_parts = Vec::new();
                    let mut jp_parts = Vec::new();
                    for ch in cand_text.chars() {
                        let cs = ch.to_string();
                        let rds = cantonese::lookup_cantonese_readings(&rt.lexicon, &cs);
                        if let Some(&first) = rds.first() {
                            yale_parts.push(cantonese::jyutping_to_yale_diacritic(first));
                            jp_parts.push(first.to_string());
                        }
                    }
                    if !yale_parts.is_empty() {
                        meta.push(format!("{lbl_yale}:{}", yale_parts.join(" ")));
                        jp_meta = Some(format!("{lbl_jp}:{}", jp_parts.join(" ")));
                    }
                }
                let mut cj_rads = cj3
                    .as_ref()
                    .map(|t| t.reverse_lookup_radicals(&cand_text))
                    .unwrap_or_default();
                if cj_rads.is_empty() {
                    if let Some(ref tbl) = cj5 {
                        cj_rads = tbl.reverse_lookup_radicals(&cand_text);
                    }
                }
                if !cj_rads.is_empty() {
                    meta.push(format!("{lbl_cj}:{}", cj_rads[0]));
                }
                if let Some(ref tbl) = st5 {
                    let rads = tbl.reverse_lookup_radicals(&cand_text);
                    if !rads.is_empty() {
                        meta.push(format!("{lbl_st5}:{}", rads[0]));
                    }
                }
                if let Some(jp) = jp_meta {
                    meta.push(jp);
                }
                let label = if meta.is_empty() {
                    format!("{cand_text}  [{lbl_canto}:{canto_q}]")
                } else {
                    format!("{cand_text}  [{}]", meta.join(" · "))
                };
                items.push((label, cand_text));
            }
        } else if (q.starts_with('p') || q.starts_with('P')) && q.len() >= 2 {
            let raw_py = q[1..].to_ascii_lowercase();
            let mut probe = HanyuPinyinComposer::new();
            let mut ok = true;
            for ch in raw_py.chars() {
                if ch.is_ascii_lowercase() {
                    if !probe.push_letter(ch) {
                        ok = false;
                        break;
                    }
                } else if ch == '\'' {
                    if !probe.push_apostrophe() {
                        ok = false;
                        break;
                    }
                } else if ('1'..='5').contains(&ch) {
                    if !probe.push_tone_digit(ch) {
                        ok = false;
                        break;
                    }
                } else {
                    ok = false;
                    break;
                }
            }
            if ok && !probe.is_empty() {
                let cands = probe.collect_candidates(
                    &rt.lexicon,
                    &rt.user_cache,
                    false,
                    "",
                    EngineRuntime::matches_encoding_filter,
                );
                let cj3 = rt.lookup_cin_table("Generic-cj-cin");
                let cj5 = rt.lookup_cin_table("Generic-cj5-hk-cin");
                let lbl_py = ui_loc.pick("拼音", "拼音", "Pinyin");
                let lbl_cj = ui_loc.pick("倉頡", "仓颉", "Cangjie");
                let lbl_yale = ui_loc.pick("耶魯", "耶鲁", "Yale");
                for cand in cands.into_iter().take(18) {
                    let mut meta = Vec::new();
                    let mut py_parts = Vec::new();
                    for ch in cand.text.chars() {
                        let cs = ch.to_string();
                        let rds = pinyin::lookup_pinyin_readings(&rt.lexicon, &cs);
                        if let Some(&first) = rds.first() {
                            py_parts.push(pinyin::format_toned_token_diacritic(first));
                        }
                    }
                    if !py_parts.is_empty() {
                        meta.push(format!("{lbl_py}:{}", py_parts.join(" ")));
                    }
                    if cand.text.chars().count() == 1 {
                        let mut cj_rads = cj3
                            .as_ref()
                            .map(|t| t.reverse_lookup_radicals(&cand.text))
                            .unwrap_or_default();
                        if cj_rads.is_empty() {
                            if let Some(ref tbl) = cj5 {
                                cj_rads = tbl.reverse_lookup_radicals(&cand.text);
                            }
                        }
                        if !cj_rads.is_empty() {
                            meta.push(format!("{lbl_cj}:{}", cj_rads[0]));
                        }
                        let canto_rds = cantonese::lookup_cantonese_readings(&rt.lexicon, &cand.text);
                        if !canto_rds.is_empty() {
                            meta.push(format!(
                                "{lbl_yale}:{}",
                                cantonese::format_reverse_lookup_yale(&canto_rds[..canto_rds.len().min(2)])
                            ));
                        }
                    }
                    let label = if meta.is_empty() {
                        format!("{}  [{lbl_py}:{raw_py}]", cand.text)
                    } else {
                        format!("{}  [{}]", cand.text, meta.join(" · "))
                    };
                    items.push((label, cand.text));
                }
            }
        } else if (q.starts_with('b') || q.starts_with('B')) && q.len() >= 2 {
            let keys = &q[1..];
            let layout = rt.smart_mandarin_config().layout;
            let mut syl = layout.syllable_from_key_sequence(keys);
            if syl.is_empty() && layout != KeyboardLayout::Standard {
                syl = KeyboardLayout::Standard.syllable_from_key_sequence(keys);
            }
            if !syl.is_empty() {
                let abs = syl.absolute_order_string();
                let bpmf = syl.composed_string();
                let mut chars = rt.lexicon.find_bpmf_chars(&abs);
                if chars.is_empty() {
                    chars = rt
                        .lexicon
                        .find_unigrams(&abs)
                        .into_iter()
                        .map(|h| h.value.to_string())
                        .collect();
                }
                let cj = rt.lookup_cin_table("Generic-cj-cin");
                let simp = rt.lookup_cin_table("Generic-simplex-cin");
                let lbl_bpmf = ui_loc.pick("注音", "注音", "Bopomofo");
                let lbl_cj = ui_loc.pick("倉頡", "仓颉", "Cangjie");
                let lbl_simp = ui_loc.pick("速成", "速成", "Quick");
                for ch in chars.into_iter().take(18) {
                    let mut meta = Vec::new();
                    for cin in rt.user_cins.values() {
                        let rads = cin.reverse_lookup_radicals(&ch);
                        if !rads.is_empty() {
                            meta.push(format!("{}:{}", cin.localized_name(&rt.locale), rads[0]));
                        }
                    }
                    meta.push(format!("{lbl_bpmf}:{bpmf}"));
                    if let Some(ref tbl) = cj {
                        let rads = tbl.reverse_lookup_radicals(&ch);
                        if !rads.is_empty() {
                            meta.push(format!("{lbl_cj}:{}", rads[0]));
                        }
                    }
                    if let Some(ref tbl) = simp {
                        let rads = tbl.reverse_lookup_radicals(&ch);
                        if !rads.is_empty() {
                            meta.push(format!("{lbl_simp}:{}", rads[0]));
                        }
                    }
                    items.push((format!("{ch}  [{}]", meta.join(" · ")), ch));
                }
            }
        } else if (q.starts_with('c') || q.starts_with('C')) && q.len() >= 2 {
            let raw_rad_keys = &q[1..];
            let mut found_chars: Vec<String> = Vec::new();
            let lookup_cin = |cin: &CinTable, key: &str| -> Vec<String> {
                if key.contains('?') || key.contains('*') {
                    cin.lookup_wildcard(key, Some('?'), Some('*'), 27)
                } else {
                    cin.lookup_exact(key)
                }
            };
            let mut active_cin_matched = false;
            if let Some(active_cin) = rt.lookup_cin_table(&self.active_im) {
                let active_cfg = rt.generic_im_config(&self.active_im);
                let norm_key = EngineRuntime::normalize_generic_query_key(
                    &self.active_im,
                    &active_cin,
                    raw_rad_keys,
                    Some('*'),
                    active_cfg.use_uiojkl_stroke_keys,
                );
                found_chars = lookup_cin(&active_cin, &norm_key);
                active_cin_matched = !found_chars.is_empty();
            }
            let cj3 = rt.lookup_cin_table("Generic-cj-cin");
            let cj5 = rt.lookup_cin_table("Generic-cj5-hk-cin");
            let simp3 = rt.lookup_cin_table("Generic-simplex-cin");
            let simp5 = rt.lookup_cin_table("Generic-simplex5-hk-cin");
            if found_chars.is_empty() {
                if let Some(ref cj) = cj3 {
                    found_chars = lookup_cin(cj, raw_rad_keys);
                }
            }
            if found_chars.is_empty() {
                if let Some(ref cj) = cj5 {
                    found_chars = lookup_cin(cj, raw_rad_keys);
                }
            }
            // Append deduplicated 2-key Quick matches behind exact Cangjie matches when falling back
            // from non-.cin IMs (e.g. SmartCantonese/SmartMandarin), so 2-key Cangjie entries like
            // `ha -> 白` never shadow 2-key Quick `ha -> 白, 昏, 徇, 香, ...`.
            let is_two_key_exact = !raw_rad_keys.contains('*')
                && !raw_rad_keys.contains('?')
                && raw_rad_keys.chars().count() == 2;
            if found_chars.is_empty() || (!active_cin_matched && is_two_key_exact) {
                let mut quick_hits = simp3
                    .as_ref()
                    .map(|s| lookup_cin(s, raw_rad_keys))
                    .unwrap_or_default();
                if quick_hits.is_empty() {
                    if let Some(ref s) = simp5 {
                        quick_hits = lookup_cin(s, raw_rad_keys);
                    }
                }
                for ch in quick_hits {
                    if !found_chars.contains(&ch) {
                        found_chars.push(ch);
                    }
                }
            }
            // Fall back to imported user .cin tables only after built-in Cangjie/Quick tables
            // so phonetic tables (e.g. NewYale.cin, KeyPinyin.cin) never shadow Cangjie `ha -> 白`
            // or Quick `ha -> 香`; prefer Cangjie-like custom tables first.
            if found_chars.is_empty() {
                for (id, cin) in &rt.user_cins {
                    if cin.is_cangjie_like(id) {
                        let hits = lookup_cin(cin, raw_rad_keys);
                        if !hits.is_empty() {
                            found_chars = hits;
                            break;
                        }
                    }
                }
            }
            if found_chars.is_empty() {
                for (id, cin) in &rt.user_cins {
                    if !cin.is_cangjie_like(id) {
                        let hits = lookup_cin(cin, raw_rad_keys);
                        if !hits.is_empty() {
                            found_chars = hits;
                            break;
                        }
                    }
                }
            }
            let lbl_yale = ui_loc.pick("耶魯", "耶鲁", "Yale");
            let lbl_jp = ui_loc.pick("粵拼", "粤拼", "Jyutping");
            let lbl_cj = ui_loc.pick("倉頡", "仓颉", "Cangjie");
            let lbl_simp = ui_loc.pick("速成", "速成", "Quick");
            let lbl_bpmf = ui_loc.pick("注音", "注音", "Bopomofo");
            let lbl_rads = ui_loc.pick("字根", "字根", "Radicals");
            let prefer_jp = rt.smart_cantonese_config().scheme == CantoneseScheme::Jyutping;
            let want_bpmf_context = self.active_im == "SmartMandarin"
                || self.active_im == "TraditionalMandarin"
                || rt.active_reverse_lookup() == "ReverseLookup-Mandarin-bpmf-cin";
            for ch in found_chars.into_iter().take(18) {
                let mut meta = Vec::new();
                for cin in rt.user_cins.values() {
                    let rads = cin.reverse_lookup_radicals(&ch);
                    if !rads.is_empty() {
                        meta.push(format!("{}:{}", cin.localized_name(&rt.locale), rads[0]));
                    }
                }
                let mut cj_rads = cj3
                    .as_ref()
                    .map(|t| t.reverse_lookup_radicals(&ch))
                    .unwrap_or_default();
                if cj_rads.is_empty() {
                    if let Some(ref tbl) = cj5 {
                        cj_rads = tbl.reverse_lookup_radicals(&ch);
                    }
                }
                if !cj_rads.is_empty() {
                    meta.push(format!("{lbl_cj}:{}", cj_rads[0]));
                }
                let mut simp_rads = simp3
                    .as_ref()
                    .map(|t| t.reverse_lookup_radicals(&ch))
                    .unwrap_or_default();
                if simp_rads.is_empty() {
                    if let Some(ref tbl) = simp5 {
                        simp_rads = tbl.reverse_lookup_radicals(&ch);
                    }
                }
                if !simp_rads.is_empty() {
                    meta.push(format!("{lbl_simp}:{}", simp_rads[0]));
                }
                let mut has_canto_reading = false;
                if ch.chars().count() == 1 {
                    let rds = cantonese::lookup_cantonese_readings(&rt.lexicon, &ch);
                    if !rds.is_empty() {
                        let yale_str = format!(
                            "{lbl_yale}:{}",
                            cantonese::format_reverse_lookup_yale(&rds[..rds.len().min(2)])
                        );
                        let jp_str = format!(
                            "{lbl_jp}:{}",
                            cantonese::format_reverse_lookup_jyutping(&rds[..rds.len().min(2)])
                        );
                        if prefer_jp {
                            meta.push(jp_str);
                            meta.push(yale_str);
                        } else {
                            meta.push(yale_str);
                            meta.push(jp_str);
                        }
                        has_canto_reading = true;
                    }
                }
                if !has_canto_reading || want_bpmf_context {
                    let mut readings = Vec::new();
                    for k in rt.lexicon.find_bpmf_keys_for_char(&ch) {
                        let comp = BopomofoSyllable::from_absolute_order_string(&k).composed_string();
                        if !comp.is_empty() && !readings.contains(&comp) {
                            readings.push(comp);
                        }
                    }
                    if !readings.is_empty() {
                        meta.push(format!("{lbl_bpmf}:{}", readings.join("/")));
                    }
                }
                let label = if meta.is_empty() {
                    format!("{ch}  [{lbl_rads}:{raw_rad_keys}]")
                } else {
                    format!("{ch}  [{}]", meta.join(" · "))
                };
                items.push((label, ch));
            }
        } else if q
            .chars()
            .all(|c| c.is_ascii_digit() || matches!(c, '+' | '-' | '*' | '/' | '.' | '(' | ')' | ' '))
            && q.chars().any(|c| matches!(c, '+' | '-' | '*' | '/'))
            && q.chars().any(|c| c.is_ascii_digit())
        {
            let expr = q.trim();
            if let Some(val) = eval_simple_arithmetic(expr) {
                let res_str = if val.fract().abs() < 1e-9 {
                    format!("{}", val.round() as i64)
                } else {
                    format!("{val}")
                };
                items.push((res_str.clone(), res_str.clone()));
                let eq = format!("{expr}={res_str}");
                items.push((eq.clone(), eq));
                if val >= 0.0 && val.fract().abs() < 1e-9 && val <= 999_999_999_999.0 {
                    let int_s = format!("{}", val.round() as u64);
                    if let Some((fin_disp, fin_val)) = format_chinese_numerals(&int_s).into_iter().next() {
                        items.push((fin_disp, fin_val));
                    }
                }
            }
        }

        self.tooltip.clear();
        if items.is_empty() {
            self.close_candidates();
        } else {
            self.candidates = CandidateState::OneKey(items);
            self.cand_sel_keys = self.one_key_sel_keys();
            self.cand_page = 0;
            self.cand_highlight = 0;
        }
    }

    fn one_key_sel_keys(&self) -> Vec<char> {
        let direct_digits = self.one_key_locked
            || self.one_key_input.eq_ignore_ascii_case("d")
            || self.one_key_input.eq_ignore_ascii_case("t");
        if direct_digits {
            "123456789".chars().collect()
        } else {
            // Honest bullet markers while digits route to cheque/math input (locked on Down/Up or Space).
            vec!['·'; 9]
        }
    }

    fn lock_generic_live_compose_if_any(&mut self) {
        if let CandidateState::Generic {
            live_compose: lc, ..
        } = &mut self.candidates
        {
            *lc = false;
        }
        if let CandidateState::Blended {
            live_compose: lc, ..
        } = &mut self.candidates
        {
            *lc = false;
        }
    }

    fn handle_candidate_panel_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> Option<bool> {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;

        // AssociatedPhrase requires Shift+1..9 to pick and supports 1-press paging
        // (`PageDown`/`PageUp`/`Up`/`Down`, plus bare `Left`/`Right` in vertical layout matching
        // `CandidateState::Generic` and `KeyKeyMac`'s `◀ 1/N ▶` footer); any other typing or
        // editor-selection key (`Shift+Left`/`Shift+Right`, etc.) dismisses cleanly and passes through.
        if matches!(self.candidates, CandidateState::Associated(_)) {
            let pc = self.page_count().max(1);
            let horizontal = rt.appearance.horizontal_candidate_panel;
            match key_code {
                KEY_ESC => {
                    self.close_candidates();
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_PAGE_DOWN => {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_PAGE_UP => {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_DOWN if !ctrl && !alt => {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_UP if !ctrl && !alt => {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_RIGHT if !horizontal && !ctrl && !alt && !shift => {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_LEFT if !horizontal && !ctrl && !alt && !shift => {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                KEY_SPACE
                    if !ctrl
                        && !alt
                        && !shift
                        && rt.associated_phrase_space_pages()
                        && pc > 1 =>
                {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                _ => {}
            }
            if shift && !ctrl && !alt && (33..=126).contains(&key_code) {
                let digit_idx = match key_code as u8 as char {
                    '!' | '1' => Some(0),
                    '@' | '2' => Some(1),
                    '#' | '3' => Some(2),
                    '$' | '4' => Some(3),
                    '%' | '5' => Some(4),
                    '^' | '6' => Some(5),
                    '&' | '7' => Some(6),
                    '*' | '8' => Some(7),
                    '(' | '9' => Some(8),
                    _ => None,
                };
                if let Some(idx) = digit_idx {
                    if idx < self.current_page_len() {
                        let global = self.cand_page * self.per_page() + idx;
                        let ok = self.apply_candidate_index(rt, global);
                        return Some(ok);
                    }
                }
            }
            // Dismiss associated phrase popup and let the key be processed normally.
            self.close_candidates();
            self.state_changed = true;
            return None;
        }

        // In SmartCantonese, candidates stay live and non-modal during typing (like rime-cantonese,
        // TypeDuck, and macOS Cantonese): 1..9, 0 select immediately, Space sends (default) or pages
        // per user setting, `-`/`=`/`PgUp`/`PgDn` page, while letters, Backspace, arrows, Tab, and
        // HK punctuation flow seamlessly.
        if let CandidateState::Cantonese { focused, .. } = &self.candidates {
            let is_focused = *focused;
            return self.handle_cantonese_candidate_panel_key(
                rt,
                key_code,
                ov_modifiers,
                is_focused,
            );
        }

        if let CandidateState::Pinyin { focused, .. } = &self.candidates {
            let is_focused = *focused;
            return self.handle_pinyin_candidate_panel_key(
                rt,
                key_code,
                ov_modifiers,
                is_focused,
            );
        }

        // In Generic .cin candidate panels, plain Backspace edits the reading buffer directly
        // and re-composes when ComposeWhileTyping is enabled (matching OVIMGeneric.cpp:564-568).
        if matches!(
            self.candidates,
            CandidateState::Generic { .. } | CandidateState::Blended { .. }
        ) && (!self.generic_keys.is_empty() || !self.english_fallback_keys.is_empty())
            && key_code == KEY_BACKSPACE
            && !ctrl
            && !alt
        {
            return None;
        }

        let horizontal = rt.appearance.horizontal_candidate_panel;
        let pc = self.page_count().max(1);
        let cur_len = self.current_page_len().max(1);

        match key_code {
            KEY_ESC => {
                if matches!(self.candidates, CandidateState::Blended { .. })
                    && self.active_im == BLENDED_MIXED_ID
                    && !self.generic_keys.is_empty()
                    && !rt.blended_mixed_config().clear_composing_text_with_esc
                {
                    self.beep = true;
                    self.state_changed = true;
                    return Some(true);
                }
                let is_generic = matches!(
                    self.candidates,
                    CandidateState::Generic { .. } | CandidateState::Blended { .. }
                );
                self.close_candidates();
                if is_generic {
                    self.clear_generic_keys();
                    self.english_fallback_keys.clear();
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_RETURN
                if shift
                    && !ctrl
                    && !alt
                    && matches!(
                        self.candidates,
                        CandidateState::Generic { .. } | CandidateState::Blended { .. }
                    )
                    && (!self.generic_keys.is_empty() || !self.english_fallback_keys.is_empty()) =>
            {
                let raw: String = if !self.english_fallback_keys.is_empty() {
                    self.english_fallback_keys.clone()
                } else {
                    self.generic_raw_keys.iter().collect()
                };
                self.clear_generic_keys();
                self.english_fallback_keys.clear();
                self.close_candidates();
                self.finalize_commit(rt, &raw);
                Some(true)
            }
            KEY_RETURN => {
                if let CandidateState::Blended {
                    live_compose: true,
                    query_key,
                    ..
                } = &self.candidates
                {
                    let raw = if !self.english_fallback_keys.is_empty() {
                        self.english_fallback_keys.clone()
                    } else if !self.generic_raw_keys.is_empty() {
                        self.generic_raw_keys.iter().collect()
                    } else {
                        query_key.clone()
                    };
                    self.clear_generic_keys();
                    self.english_fallback_keys.clear();
                    self.close_candidates();
                    self.finalize_commit(rt, &raw);
                    return Some(true);
                }
                let global = self.cand_page * self.per_page() + self.cand_highlight;
                Some(self.apply_candidate_index(rt, global))
            }
            KEY_SPACE => match &self.candidates {
                CandidateState::Blended { .. } => {
                    if !rt.active_im_use_space_as_first_candidate(&self.active_im) && pc > 1 {
                        self.lock_generic_live_compose_if_any();
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        Some(true)
                    } else {
                        let global = self.cand_page * self.per_page() + self.cand_highlight;
                        Some(self.apply_candidate_index(rt, global))
                    }
                }
                CandidateState::Smart(_) => {
                    if rt.smart_mandarin_config().use_space_as_first_candidate {
                        let global = self.cand_page * self.per_page() + self.cand_highlight;
                        Some(self.apply_candidate_index(rt, global))
                    } else {
                        if pc > 1 {
                            self.cand_page = (self.cand_page + 1) % pc;
                            self.cand_highlight = 0;
                        }
                        self.state_changed = true;
                        Some(true)
                    }
                }
                CandidateState::Generic {
                    items,
                    live_compose,
                    module_id,
                    ..
                } => {
                    let is_stroke5 = module_id.eq_ignore_ascii_case("Generic-stroke5-cin");
                    let single_item = items.len() == 1;
                    let is_live = *live_compose;
                    let send_first_one_page =
                        rt.generic_im_config(module_id).send_first_with_space_one_page;
                    if (is_live && is_stroke5) || (is_live && single_item) {
                        let global = self.cand_page * self.per_page() + self.cand_highlight;
                        Some(self.apply_candidate_index(rt, global))
                    } else if self.cand_sel_keys.first() == Some(&' ') {
                        let global = self.cand_page * self.per_page();
                        Some(self.apply_candidate_index(rt, global))
                    } else if pc == 1 && send_first_one_page {
                        let global = self.cand_page * self.per_page() + self.cand_highlight;
                        Some(self.apply_candidate_index(rt, global))
                    } else if pc == 1 {
                        // Lock a multi-candidate live list on Space (like OVIMGeneric) and preserve
                        // current highlight when already locked on a single-page list.
                        self.lock_generic_live_compose_if_any();
                        self.state_changed = true;
                        Some(true)
                    } else {
                        self.lock_generic_live_compose_if_any();
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        Some(true)
                    }
                }
                _ => {
                    if pc > 1 {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                    }
                    self.state_changed = true;
                    Some(true)
                }
            },
            KEY_PAGE_DOWN | KEY_TAB => {
                self.lock_generic_live_compose_if_any();
                self.cand_page = (self.cand_page + 1) % pc;
                self.cand_highlight = 0;
                self.state_changed = true;
                Some(true)
            }
            KEY_PAGE_UP => {
                self.lock_generic_live_compose_if_any();
                self.cand_page = if self.cand_page == 0 {
                    pc - 1
                } else {
                    self.cand_page - 1
                };
                self.cand_highlight = 0;
                self.state_changed = true;
                Some(true)
            }
            KEY_DOWN => {
                self.lock_generic_live_compose_if_any();
                if horizontal {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                } else if self.cand_highlight + 1 < cur_len {
                    self.cand_highlight += 1;
                } else {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_UP => {
                self.lock_generic_live_compose_if_any();
                if horizontal {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                } else if self.cand_highlight > 0 {
                    self.cand_highlight -= 1;
                } else {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = self.current_page_len().saturating_sub(1);
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_RIGHT => {
                self.lock_generic_live_compose_if_any();
                if horizontal {
                    if self.cand_highlight + 1 < cur_len {
                        self.cand_highlight += 1;
                    } else {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                    }
                } else {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_LEFT => {
                self.lock_generic_live_compose_if_any();
                if horizontal {
                    if self.cand_highlight > 0 {
                        self.cand_highlight -= 1;
                    } else {
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                        self.cand_highlight = self.current_page_len().saturating_sub(1);
                    }
                } else {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_DELETE => Some(self.handle_candidate_delete_or_exclude(rt)),
            KEY_BACKSPACE if ctrl && !alt => Some(self.handle_candidate_delete_or_exclude(rt)),
            KEY_BACKSPACE => {
                self.close_candidates();
                self.state_changed = true;
                Some(true)
            }
            c if !ctrl && !alt && (33..=126).contains(&c) => {
                let raw_ch = c as u8 as char;
                let ch = raw_ch.to_ascii_lowercase();
                let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;
                // Opt-in G6 one-handed Numpad mode for `Generic-stroke5-cin`: intercept `MOD_NUMLOCK`
                // BEFORE `cand_sel_keys` (`"123456789"`) so live stroke keys (`78945` + `6` wildcard)
                // and `.` (delete/unlock), `0` (lock/confirm), `+`/`*`/`-`/`/` (page) work cleanly
                // without being hijacked as candidate selection digits on the 2nd stroke.
                // Guard `module_id == &self.active_im` so multi-entry `UseOverrideTable` punctuation
                // popups keep normal `1..9` selection.
                if numlock {
                    if let CandidateState::Generic {
                        live_compose,
                        module_id,
                        ..
                    } = &self.candidates
                    {
                        if module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
                            && module_id == &self.active_im
                        {
                            let cfg = rt.generic_im_config(module_id);
                            if cfg.use_numpad_stroke_keys {
                                if *live_compose {
                                    if EngineRuntime::map_stroke5_numpad_key(module_id, &cfg, raw_ch)
                                        .is_some()
                                    {
                                        let has_buffered_wc = self.generic_keys.iter().any(|&k| {
                                            Some(k) == cfg.match_one_char
                                                || Some(k) == cfg.match_zero_or_more_char
                                                || EngineRuntime::is_stroke5_wildcard_alias(
                                                    module_id,
                                                    k,
                                                    cfg.match_zero_or_more_char,
                                                    cfg.use_uiojkl_stroke_keys,
                                                )
                                        });
                                        let is_wc =
                                            raw_ch == '6' && cfg.match_zero_or_more_char.is_some();
                                        let max_key_cap = if is_wc || has_buffered_wc {
                                            cfg.max_radical_length.saturating_add(2)
                                        } else {
                                            cfg.max_radical_length
                                        };
                                        if self.generic_keys.len() >= max_key_cap {
                                            let global = self.cand_page * self.per_page()
                                                + self.cand_highlight;
                                            let _ = self.apply_candidate_index(rt, global);
                                            self.close_candidates();
                                        }
                                        return None;
                                    }
                                    match raw_ch {
                                        '.' if !self.generic_keys.is_empty() => return None,
                                        '0' => {
                                            self.lock_generic_live_compose_if_any();
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                        '+' | '*' => {
                                            self.lock_generic_live_compose_if_any();
                                            if pc > 1 {
                                                self.cand_page = (self.cand_page + 1) % pc;
                                                self.cand_highlight = 0;
                                            }
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                        '-' | '/' => {
                                            self.lock_generic_live_compose_if_any();
                                            if pc > 1 {
                                                self.cand_page = if self.cand_page == 0 {
                                                    pc - 1
                                                } else {
                                                    self.cand_page - 1
                                                };
                                                self.cand_highlight = 0;
                                            }
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                        _ => {
                                            self.beep = true;
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                    }
                                } else {
                                    // Locked candidate selection phase (`live_compose == false`):
                                    match raw_ch {
                                        '1'..='9' => {
                                            // Fall through to `cand_sel_keys` below to select slot 1..9
                                            // (or beep cleanly if `pos >= current_page_len()`).
                                        }
                                        '0' => {
                                            if !self.cand_sel_keys.contains(&'0') {
                                                let global = self.cand_page * self.per_page()
                                                    + self.cand_highlight;
                                                return Some(
                                                    self.apply_candidate_index(rt, global),
                                                );
                                            }
                                        }
                                        '+' | '*' => {
                                            if pc > 1 {
                                                self.cand_page = (self.cand_page + 1) % pc;
                                                self.cand_highlight = 0;
                                            }
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                        '-' | '/' => {
                                            if pc > 1 {
                                                self.cand_page = if self.cand_page == 0 {
                                                    pc - 1
                                                } else {
                                                    self.cand_page - 1
                                                };
                                                self.cand_highlight = 0;
                                            }
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                        '.' => {
                                            if !self.generic_keys.is_empty()
                                                && cfg.compose_while_typing
                                            {
                                                if let CandidateState::Generic {
                                                    live_compose, ..
                                                } = &mut self.candidates
                                                {
                                                    *live_compose = true;
                                                }
                                                self.cand_page = 0;
                                                self.cand_highlight = 0;
                                            } else {
                                                self.close_candidates();
                                            }
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                        _ => {
                                            self.beep = true;
                                            self.state_changed = true;
                                            return Some(true);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // Inspect Generic .cin metadata before selkey matching so:
                // 1) Shift + Alpha commits lowercase English in case-insensitive tables even when
                //    `%selkey` contains alphabetic keys (e.g. `%selkey asdfghjkl`), and
                // 2) Case-sensitive `%keep_key_case` tables do not fold shifted uppercase radicals
                //    onto lowercase alphabetic `%selkey` characters.
                // Always check `self.active_im` (not the popup's `module_id`) before returning
                // `None`, because multi-entry `UseOverrideTable` popups carry `module_id != active_im`
                // while fallthrough dispatches to `handle_generic_cin_key(rt, &self.active_im, ...)`.
                if let CandidateState::Blended { live_compose, .. } = self.candidates {
                    if live_compose
                        && self.blended_should_extend_ascii_token(
                            raw_ch, shift, caps_lock, numlock,
                        )
                    {
                        return None;
                    }
                    if !numlock && !shift && raw_ch == '-' && pc > 1 {
                        self.lock_generic_live_compose_if_any();
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    if !numlock && !shift && raw_ch == '=' && pc > 1 {
                        self.lock_generic_live_compose_if_any();
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    if !numlock && (shift || caps_lock) && raw_ch.is_ascii_alphabetic() {
                        return None;
                    }
                    if !shift {
                        let allow_selkey = !live_compose || !raw_ch.is_ascii_alphabetic();
                        if allow_selkey {
                            if let Some(pos) = self
                                .cand_sel_keys
                                .iter()
                                .position(|k| *k != ' ' && k.to_ascii_lowercase() == ch)
                            {
                                if pos < self.current_page_len() {
                                    let global = self.cand_page * self.per_page() + pos;
                                    return Some(self.apply_candidate_index(rt, global));
                                }
                                self.beep = true;
                                return Some(true);
                            }
                        }
                    }
                    if !numlock
                        && !caps_lock
                        && ((!shift && raw_ch.is_ascii_lowercase())
                            || (self.active_im == BLENDED_MIXED_ID && matches!(raw_ch, '?' | '*')))
                    {
                        return None;
                    }
                    if !numlock && (!matches!(raw_ch, '<' | '>') || pc <= 1) {
                        let cj_cfg = rt.generic_im_config(
                            rt.blended_mixed_config().cangjie_module_id(),
                        );
                        if let Some(punct) = Self::generic_punctuation_for_key(rt, &cj_cfg, raw_ch)
                        {
                            let start_len = self.committed.len();
                            let global = self.cand_page * self.per_page() + self.cand_highlight;
                            let _ = self.apply_candidate_index(rt, global);
                            self.close_candidates();
                            self.finalize_commit(rt, &punct);
                            if self.committed.len() > start_len {
                                self.last_committed = self.committed[start_len..].to_string();
                            }
                            return Some(true);
                        }
                    }
                    if raw_ch == '<' || (numlock && !shift && raw_ch == '-') {
                        self.lock_generic_live_compose_if_any();
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    if raw_ch == '>' || (numlock && !shift && raw_ch == '+') {
                        self.lock_generic_live_compose_if_any();
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    self.beep = true;
                    return Some(true);
                }
                let (generic_cin, active_cin) =
                    if let CandidateState::Generic { module_id, .. } = &self.candidates {
                        (
                            rt.lookup_cin_table(module_id),
                            rt.lookup_cin_table(&self.active_im),
                        )
                    } else {
                        (None, None)
                    };
                if let Some(ref cin) = active_cin {
                    if !numlock
                        && ((shift && !cin.case_sensitive) || caps_lock)
                        && raw_ch.is_ascii_alphabetic()
                    {
                        return None;
                    }
                }
                if let Some(ref cin) = generic_cin {
                    // When a live ComposeWhileTyping custom table has a longer radical key starting
                    // with `generic_keys + key` (e.g. `a` -> `甲` and `a0` -> `乙`), let the key
                    // extend the live reading instead of being hijacked by a matching selection key
                    // such as `0`. Locked panels (`live_compose == false`) keep selection keys active.
                    if let CandidateState::Generic {
                        live_compose: true,
                        module_id,
                        ..
                    } = &self.candidates
                    {
                        let cfg = rt.generic_im_config(module_id);
                        let allow_radical = !numlock
                            && module_id == &self.active_im
                            && (!shift || !raw_ch.is_ascii_alphabetic() || cin.case_sensitive);
                        if allow_radical
                            && self.generic_keys.len() < cfg.max_radical_length
                            && cin.is_valid_key_stroke5_aware(
                                raw_ch,
                                cfg.match_one_char,
                                cfg.match_zero_or_more_char,
                                cfg.use_uiojkl_stroke_keys,
                            )
                        {
                            let mut next_prefix =
                                String::with_capacity(self.generic_keys.len() + 1);
                            for &gk in &self.generic_keys {
                                next_prefix.push(gk);
                            }
                            next_prefix.push(if cin.case_sensitive { raw_ch } else { ch });
                            let norm_next_prefix = EngineRuntime::normalize_generic_query_key(
                                module_id,
                                cin,
                                &next_prefix,
                                cfg.match_zero_or_more_char,
                                cfg.use_uiojkl_stroke_keys,
                            );
                            if cin.has_key_with_prefix(&norm_next_prefix) {
                                return None;
                            }
                        }
                    }
                }
                let generic_case_sensitive = generic_cin
                    .as_ref()
                    .map(|cin| cin.case_sensitive)
                    .unwrap_or(false);
                let is_generic_panel = generic_cin.is_some();
                let block_alpha_sel = ((is_generic_panel && !generic_case_sensitive && shift)
                    || caps_lock)
                    && raw_ch.is_ascii_alphabetic();
                let exact_sel_match =
                    generic_case_sensitive || (!is_generic_panel && shift);
                if !block_alpha_sel {
                    if let Some(pos) = self.cand_sel_keys.iter().position(|k| {
                        *k != ' '
                            && if exact_sel_match {
                                *k == raw_ch
                            } else {
                                k.to_ascii_lowercase() == ch
                            }
                    }) {
                        if pos < self.current_page_len() {
                            let global = self.cand_page * self.per_page() + pos;
                            return Some(self.apply_candidate_index(rt, global));
                        }
                        self.beep = true;
                        return Some(true);
                    }
                }
                // For Generic .cin candidate panels: valid radical keys in `self.active_im` either
                // continue live ComposeWhileTyping or auto-commit the highlighted candidate and start
                // the next composition (matching `OVIMGenericContext::candidateNonPanelKeyReceived`).
                if let CandidateState::Generic { live_compose, .. } = &self.candidates {
                    let live = *live_compose;
                    // Global Mode 2 (`EnableEnglishTranslation`):
                    // 1) In Quick 3/5 (`simplex`), if a 2-key Quick panel is open and the user
                    //    types a 3rd lowercase letter forming a valid `@E:` prefix (`but`, `forget`,
                    //    `sometimes`, `help`), extend into English translation instead of committing Quick #1.
                    // 2) In Cangjie 3/5 or Stroke5, allow lowercase letters to extend an active
                    //    `@E:` English word past `max_radical_length` or non-stroke keys.
                    if rt.is_english_translation_enabled()
                        && !numlock
                        && !shift
                        && !caps_lock
                        && raw_ch.is_ascii_lowercase()
                        && !self.generic_keys.is_empty()
                        && self.generic_keys.len() < BLENDED_MAX_KEY_LEN
                        && self.generic_keys.iter().all(|k| k.is_ascii_lowercase())
                    {
                        let mut extended: String = self.generic_keys.iter().collect();
                        extended.push(ch);
                        let is_quick = self.active_im.eq_ignore_ascii_case("Generic-simplex-cin")
                            || self.active_im.eq_ignore_ascii_case("Generic-simplex5-hk-cin");
                        let is_cj = self.active_im.eq_ignore_ascii_case("Generic-cj-cin")
                            || self.active_im.eq_ignore_ascii_case("Generic-cj5-hk-cin");
                        let is_stroke5 = self.active_im.eq_ignore_ascii_case("Generic-stroke5-cin");
                        let has_en_prefix = rt.has_english_translation_prefix(&extended);
                        if (is_quick && !live && self.generic_keys.len() == 2 && has_en_prefix)
                            || ((is_quick || is_cj || is_stroke5) && live && has_en_prefix)
                        {
                            self.push_generic_key(ch, raw_ch);
                            self.compose_generic_english_only(rt);
                            self.state_changed = true;
                            return Some(true);
                        }
                    }
                    if let Some(cin) = active_cin {
                        let cfg = rt.generic_im_config(&self.active_im);
                        let starts_new_reading =
                            !live || self.generic_keys.len() >= cfg.max_radical_length;
                        let norm_digit = if cin.case_sensitive { raw_ch } else { ch };
                        let is_unused_start_digit = starts_new_reading
                            && raw_ch.is_ascii_digit()
                            && Some(raw_ch) != cfg.match_one_char
                            && Some(raw_ch) != cfg.match_zero_or_more_char
                            && !cin.has_key_with_prefix(&norm_digit.to_string());
                        let allow_radical = !numlock
                            && !is_unused_start_digit
                            && (!shift || !raw_ch.is_ascii_alphabetic() || cin.case_sensitive);
                        if allow_radical
                            && cin.is_valid_key_stroke5_aware(
                                raw_ch,
                                cfg.match_one_char,
                                cfg.match_zero_or_more_char,
                                cfg.use_uiojkl_stroke_keys,
                            )
                        {
                            if !starts_new_reading {
                                let is_wc_key = Some(raw_ch) == cfg.match_one_char
                                    || Some(raw_ch) == cfg.match_zero_or_more_char
                                    || EngineRuntime::is_stroke5_wildcard_alias(
                                        &self.active_im,
                                        raw_ch,
                                        cfg.match_zero_or_more_char,
                                        cfg.use_uiojkl_stroke_keys,
                                    );
                                let has_buffered_wc = self.generic_keys.iter().any(|&k| {
                                    Some(k) == cfg.match_one_char
                                        || Some(k) == cfg.match_zero_or_more_char
                                        || EngineRuntime::is_stroke5_wildcard_alias(
                                            &self.active_im,
                                            k,
                                            cfg.match_zero_or_more_char,
                                            cfg.use_uiojkl_stroke_keys,
                                        )
                                });
                                if cfg.compose_while_typing && !is_wc_key && !has_buffered_wc {
                                    let stored = if cin.case_sensitive { raw_ch } else { ch };
                                    let mut next_prefix: String = self.generic_keys.iter().collect();
                                    next_prefix.push(stored);
                                    let norm_next_prefix = EngineRuntime::normalize_generic_query_key(
                                        &self.active_im,
                                        &cin,
                                        &next_prefix,
                                        cfg.match_zero_or_more_char,
                                        cfg.use_uiojkl_stroke_keys,
                                    );
                                    let has_cin_prefix = cin.has_key_with_prefix(&norm_next_prefix);
                                    let has_en_prefix = rt.is_english_translation_enabled()
                                        && !numlock
                                        && !shift
                                        && !caps_lock
                                        && stored.is_ascii_lowercase()
                                        && self.generic_keys.len() < BLENDED_MAX_KEY_LEN
                                        && self.generic_keys.iter().all(|k| k.is_ascii_lowercase())
                                        && rt.has_english_translation_prefix(&next_prefix);
                                    if !has_cin_prefix && !has_en_prefix {
                                        // Reject dead non-prefix extension in place so the active
                                        // live candidate panel stays visible instead of vanishing
                                        // into a silent dead buffer.
                                        self.beep = true;
                                        self.state_changed = true;
                                        return Some(true);
                                    }
                                }
                                return None;
                            }
                            let global = self.cand_page * self.per_page() + self.cand_highlight;
                            let _ = self.apply_candidate_index(rt, global);
                            // Dismiss any AssociatedPhrase popup triggered by finalize_commit
                            // before falling through to compose the newly typed radical key.
                            self.close_candidates();
                            return None;
                        }
                    }
                    // Auto-commit highlighted candidate + Chinese/override punctuation while Generic
                    // candidate panel is open so 80-WPM Quick/Cangjie flow never stalls on a beep.
                    if !numlock && (!matches!(raw_ch, '<' | '>') || pc <= 1) {
                        let active_cfg = rt.generic_im_config(&self.active_im);
                        if let Some(punct) = Self::generic_punctuation_for_key(rt, &active_cfg, raw_ch) {
                            let start_len = self.committed.len();
                            let global = self.cand_page * self.per_page() + self.cand_highlight;
                            let _ = self.apply_candidate_index(rt, global);
                            self.close_candidates();
                            self.finalize_commit(rt, &punct);
                            if self.committed.len() > start_len {
                                self.last_committed = self.committed[start_len..].to_string();
                            }
                            return Some(true);
                        }
                    }
                }
                // Home-row candidate paging: `<` / `>` across all panels (not claimed by selkey or .cin radical),
                // unshifted `,` / `.` in Mandarin candidate panels, and Numpad `-` / `+` across all open panels.
                let is_mandarin_cand = matches!(
                    self.candidates,
                    CandidateState::Smart(_) | CandidateState::Traditional(_)
                );
                if raw_ch == '<'
                    || (is_mandarin_cand && raw_ch == ',')
                    || (numlock && !shift && raw_ch == '-')
                {
                    self.lock_generic_live_compose_if_any();
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                if raw_ch == '>'
                    || (is_mandarin_cand && raw_ch == '.')
                    || (numlock && !shift && raw_ch == '+')
                {
                    self.lock_generic_live_compose_if_any();
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                // Unrecognized key while candidate panel is open: consume with beep to match OpenVanilla modal panel.
                self.beep = true;
                Some(true)
            }
            c if ctrl && !alt && (33..=126).contains(&c) => {
                if matches!(self.candidates, CandidateState::Generic { .. }) {
                    self.beep = true;
                    self.state_changed = true;
                }
                Some(true)
            }
            _ => Some(true),
        }
    }

    fn refresh_cantonese_live_candidates(&mut self, rt: &EngineRuntime, focused: bool) {
        if self.cantonese.is_empty() || self.cantonese.is_marking() {
            self.close_candidates();
            return;
        }
        if !focused
            && !self.cantonese.is_cursor_before_end()
            && self
                .cantonese
                .segments()
                .last()
                .map(|s| s.is_literal)
                .unwrap_or(false)
        {
            self.close_candidates();
            return;
        }
        let choices = self
            .cantonese
            .collect_candidates(&rt.lexicon, &rt.user_cache);
        let mut extra_en: Vec<(String, String)> = Vec::new();
        if rt.is_english_translation_enabled() && !self.cantonese.is_cursor_before_end() {
            let raw = self.cantonese.raw_ascii_text();
            if raw.len() >= 3 && raw.bytes().all(|b| b.is_ascii_lowercase()) {
                let existing: HashSet<&str> = choices.iter().map(|c| c.text.as_str()).collect();
                for (text, key_en) in rt.lookup_english_translation_candidates(&raw, false, 12) {
                    if !existing.contains(text.as_str()) {
                        extra_en.push((text, format!("{key_en} · 英譯")));
                    }
                }
            }
        }
        if choices.is_empty() && extra_en.is_empty() {
            self.close_candidates();
            return;
        }
        let cfg = rt.smart_cantonese_config();
        let annotations = Self::build_cantonese_annotations(rt, &cfg, &choices);
        self.candidates = CandidateState::Cantonese {
            choices,
            annotations,
            focused,
            extra_en,
        };
        self.cand_sel_keys = cfg.selection_keys;
        self.cand_page = 0;
        self.cand_highlight = 0;
    }

    fn build_cantonese_annotations(
        rt: &EngineRuntime,
        cfg: &SmartCantoneseConfig,
        choices: &[CantoneseCandidateChoice],
    ) -> Vec<String> {
        if !cfg.show_cantonese_pronunciation || choices.is_empty() {
            return Vec::new();
        }
        choices
            .iter()
            .map(|c| crate::cantonese::format_cantonese_candidate_jyutping(&rt.lexicon, c))
            .collect()
    }

    fn handle_cantonese_candidate_panel_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
        focused: bool,
    ) -> Option<bool> {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;
        let horizontal = rt.appearance.horizontal_candidate_panel;
        let pc = self.page_count().max(1);
        let cur_len = self.current_page_len().max(1);

        if ctrl || alt {
            if ctrl && !alt && key_code == KEY_BACKSPACE {
                return Some(self.handle_candidate_delete_or_exclude(rt));
            }
            return None;
        }
        if numlock && (33..=126).contains(&key_code) {
            let raw_ch = key_code as u8 as char;
            let ch = raw_ch.to_ascii_lowercase();
            if !shift && raw_ch == '-' {
                self.cand_page = if self.cand_page == 0 {
                    pc - 1
                } else {
                    self.cand_page - 1
                };
                self.cand_highlight = 0;
                self.state_changed = true;
                return Some(true);
            }
            if !shift && raw_ch == '+' {
                self.cand_page = (self.cand_page + 1) % pc;
                self.cand_highlight = 0;
                self.state_changed = true;
                return Some(true);
            }
            if !shift {
                // Physical Numpad digits matching `cand_sel_keys` select candidates directly
                // (even when `AllowNumericToneInput` is enabled for top-row tone keys), matching
                // original Yahoo! KeyKey (`OVKey::operator==`, `PVCandidate.h:227`) and Generic/Mandarin.
                if let Some(pos) = self
                    .cand_sel_keys
                    .iter()
                    .position(|k| *k != ' ' && k.to_ascii_lowercase() == ch)
                {
                    if pos < self.current_page_len() {
                        let global = self.cand_page * self.per_page() + pos;
                        return Some(self.apply_candidate_index(rt, global));
                    }
                    self.beep = true;
                    return Some(true);
                }
            }
            if focused {
                self.beep = true;
                return Some(true);
            }
            return None;
        }

        match key_code {
            KEY_ESC => {
                if focused {
                    self.close_candidates();
                    self.state_changed = true;
                    Some(true)
                } else {
                    self.close_candidates();
                    None
                }
            }
            KEY_RETURN if shift => {
                let raw = self.cantonese.raw_ascii_text();
                self.close_candidates();
                self.cantonese.clear();
                if !raw.is_empty() {
                    self.finalize_commit(rt, &raw);
                } else {
                    self.state_changed = true;
                }
                Some(true)
            }
            KEY_RETURN => {
                if focused {
                    let global = self.cand_page * self.per_page() + self.cand_highlight;
                    Some(self.apply_candidate_index(rt, global))
                } else {
                    self.close_candidates();
                    None
                }
            }
            KEY_SPACE => {
                let cfg = rt.smart_cantonese_config();
                if !cfg.use_space_as_first_candidate {
                    if let CandidateState::Cantonese { focused: f, .. } = &mut self.candidates {
                        *f = true;
                    }
                    if pc > 1 {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                    }
                    self.state_changed = true;
                    return Some(true);
                }
                if !focused
                    && (cfg.show_candidate_list_with_space
                        || (self.cantonese.is_cursor_before_end()
                            && !self.cantonese.is_at_progressive_pin_frontier()))
                {
                    if let CandidateState::Cantonese { focused: f, .. } = &mut self.candidates {
                        *f = true;
                    }
                    self.state_changed = true;
                    return Some(true);
                }
                let global = self.cand_page * self.per_page() + self.cand_highlight;
                Some(self.apply_candidate_index(rt, global))
            }
            KEY_PAGE_DOWN => {
                self.cand_page = (self.cand_page + 1) % pc;
                self.cand_highlight = 0;
                self.state_changed = true;
                Some(true)
            }
            KEY_PAGE_UP => {
                self.cand_page = if self.cand_page == 0 {
                    pc - 1
                } else {
                    self.cand_page - 1
                };
                self.cand_highlight = 0;
                self.state_changed = true;
                Some(true)
            }
            KEY_DOWN => {
                if let CandidateState::Cantonese { focused: f, .. } = &mut self.candidates {
                    *f = true;
                }
                if horizontal {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                } else if self.cand_highlight + 1 < cur_len {
                    self.cand_highlight += 1;
                } else {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_UP => {
                if let CandidateState::Cantonese { focused: f, .. } = &mut self.candidates {
                    *f = true;
                }
                if horizontal {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                } else if self.cand_highlight > 0 {
                    self.cand_highlight -= 1;
                } else {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = self.current_page_len().saturating_sub(1);
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_RIGHT if focused && !shift => {
                if horizontal {
                    if self.cand_highlight + 1 < cur_len {
                        self.cand_highlight += 1;
                    } else {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                    }
                } else {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_LEFT if focused && !shift => {
                if horizontal {
                    if self.cand_highlight > 0 {
                        self.cand_highlight -= 1;
                    } else {
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                        self.cand_highlight = self.current_page_len().saturating_sub(1);
                    }
                } else {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_LEFT | KEY_RIGHT | KEY_HOME | KEY_END => {
                if focused {
                    self.close_candidates();
                }
                None
            }
            KEY_TAB => {
                if focused {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    Some(true)
                } else {
                    None
                }
            }
            KEY_DELETE => {
                if focused {
                    Some(self.handle_candidate_delete_or_exclude(rt))
                } else {
                    None
                }
            }
            KEY_BACKSPACE => None,
            c if (33..=126).contains(&c) => {
                let raw_ch = c as u8 as char;
                let ch = raw_ch.to_ascii_lowercase();
                if !shift && raw_ch == '-' {
                    self.cand_page = if self.cand_page == 0 {
                        pc - 1
                    } else {
                        self.cand_page - 1
                    };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                if !shift && raw_ch == '=' {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                if !shift {
                    if raw_ch.is_ascii_digit()
                        && !focused
                        && rt.smart_cantonese_config().allow_numeric_tone_input
                        && self.cantonese.can_accept_tone_digit(raw_ch)
                    {
                        return None;
                    }
                    let allow_sel = (focused || !raw_ch.is_ascii_alphabetic())
                        && !(caps_lock && raw_ch.is_ascii_alphabetic());
                    if allow_sel {
                        if let Some(pos) = self
                            .cand_sel_keys
                            .iter()
                            .position(|k| *k != ' ' && k.to_ascii_lowercase() == ch)
                        {
                            if pos < self.current_page_len() {
                                let global = self.cand_page * self.per_page() + pos;
                                return Some(self.apply_candidate_index(rt, global));
                            }
                            self.beep = true;
                            return Some(true);
                        }
                    }
                }
                if focused {
                    if !shift && !caps_lock && raw_ch.is_ascii_lowercase() {
                        return None;
                    }
                    if raw_ch == '<' || raw_ch == ',' {
                        self.cand_page = if self.cand_page == 0 {
                            pc - 1
                        } else {
                            self.cand_page - 1
                        };
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    if raw_ch == '>' || raw_ch == '.' {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    self.beep = true;
                    return Some(true);
                }
                // Live non-modal Cantonese typing: let phonetic letters, Shift+Letter, and HK punctuation pass through.
                None
            }
            _ => {
                if focused {
                    Some(true)
                } else {
                    None
                }
            }
        }
    }

    fn refresh_pinyin_live_candidates(&mut self, rt: &EngineRuntime, focused: bool) {
        if self.pinyin.is_empty() {
            self.close_candidates();
            return;
        }
        let cfg = rt.hanyu_pinyin_config();
        let choices = self.pinyin.collect_candidates(
            &rt.lexicon,
            &rt.user_cache,
            cfg.use_dynamic_frequency,
            &cfg.use_encoding,
            EngineRuntime::matches_encoding_filter,
        );
        let mut extra_en: Vec<(String, String)> = Vec::new();
        if rt.is_english_translation_enabled() {
            let raw = self.pinyin.raw_ascii_text();
            if raw.len() >= 3 && raw.bytes().all(|b| b.is_ascii_lowercase()) {
                let existing: HashSet<&str> = choices.iter().map(|c| c.text.as_str()).collect();
                for (text, key_en) in rt.lookup_english_translation_candidates(&raw, false, 12) {
                    if !existing.contains(text.as_str())
                        && EngineRuntime::matches_encoding_filter(&cfg.use_encoding, &text)
                    {
                        extra_en.push((text, format!("{key_en} · 英譯")));
                    }
                }
            }
        }
        if choices.is_empty() && extra_en.is_empty() {
            self.close_candidates();
            return;
        }
        self.candidates = CandidateState::Pinyin {
            choices,
            focused,
            extra_en,
        };
        self.cand_sel_keys = cfg.selection_keys;
        self.cand_page = 0;
        self.cand_highlight = 0;
    }

    fn handle_pinyin_candidate_panel_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
        focused: bool,
    ) -> Option<bool> {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;
        let horizontal = rt.appearance.horizontal_candidate_panel;
        let pc = self.page_count().max(1);
        let cur_len = self.current_page_len().max(1);

        if ctrl || alt {
            if ctrl && !alt && key_code == KEY_BACKSPACE {
                return Some(self.handle_candidate_delete_or_exclude(rt));
            }
            return None;
        }
        if numlock && (33..=126).contains(&key_code) {
            let raw_ch = key_code as u8 as char;
            let ch = raw_ch.to_ascii_lowercase();
            if !shift && raw_ch == '-' {
                self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                self.cand_highlight = 0;
                self.state_changed = true;
                return Some(true);
            }
            if !shift && raw_ch == '+' {
                self.cand_page = (self.cand_page + 1) % pc;
                self.cand_highlight = 0;
                self.state_changed = true;
                return Some(true);
            }
            if !shift {
                if let Some(pos) = self
                    .cand_sel_keys
                    .iter()
                    .position(|k| *k != ' ' && k.to_ascii_lowercase() == ch)
                {
                    if pos < self.current_page_len() {
                        let global = self.cand_page * self.per_page() + pos;
                        return Some(self.apply_candidate_index(rt, global));
                    }
                    self.beep = true;
                    return Some(true);
                }
            }
            if focused {
                self.beep = true;
                return Some(true);
            }
            return None;
        }

        match key_code {
            KEY_ESC => {
                if focused {
                    self.close_candidates();
                    if rt.hanyu_pinyin_config().clear_composing_text_with_esc {
                        self.pinyin.clear();
                    } else if !self.pinyin.is_empty() {
                        self.refresh_pinyin_live_candidates(rt, false);
                    }
                    self.state_changed = true;
                    Some(true)
                } else {
                    self.close_candidates();
                    None
                }
            }
            KEY_RETURN => {
                if focused && !shift {
                    let global = self.cand_page * self.per_page() + self.cand_highlight;
                    Some(self.apply_candidate_index(rt, global))
                } else {
                    let raw = self.pinyin.raw_ascii_text();
                    self.close_candidates();
                    self.pinyin.clear();
                    if !raw.is_empty() {
                        self.finalize_commit(rt, &raw);
                    } else {
                        self.state_changed = true;
                    }
                    Some(true)
                }
            }
            KEY_SPACE => {
                if !rt.hanyu_pinyin_config().use_space_as_first_candidate && pc > 1 {
                    if let CandidateState::Pinyin { focused: f, .. } = &mut self.candidates {
                        *f = true;
                    }
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    Some(true)
                } else {
                    let global = self.cand_page * self.per_page() + self.cand_highlight;
                    Some(self.apply_candidate_index(rt, global))
                }
            }
            KEY_TAB => {
                if self.pinyin.cycle_tab_tone() {
                    self.refresh_pinyin_live_candidates(rt, false);
                    self.state_changed = true;
                } else {
                    self.beep = true;
                    self.state_changed = true;
                }
                Some(true)
            }
            KEY_PAGE_DOWN => {
                self.cand_page = (self.cand_page + 1) % pc;
                self.cand_highlight = 0;
                self.state_changed = true;
                Some(true)
            }
            KEY_PAGE_UP => {
                self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                self.cand_highlight = 0;
                self.state_changed = true;
                Some(true)
            }
            KEY_DOWN => {
                if let CandidateState::Pinyin { focused: f, .. } = &mut self.candidates {
                    *f = true;
                }
                if horizontal {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                } else if self.cand_highlight + 1 < cur_len {
                    self.cand_highlight += 1;
                } else {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_UP => {
                if let CandidateState::Pinyin { focused: f, .. } = &mut self.candidates {
                    *f = true;
                }
                if horizontal {
                    self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                    self.cand_highlight = 0;
                } else if self.cand_highlight > 0 {
                    self.cand_highlight -= 1;
                } else {
                    self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                    self.cand_highlight = self.current_page_len().saturating_sub(1);
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_RIGHT if focused && !shift => {
                if horizontal {
                    if self.cand_highlight + 1 < cur_len {
                        self.cand_highlight += 1;
                    } else {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                    }
                } else {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_LEFT if focused && !shift => {
                if horizontal {
                    if self.cand_highlight > 0 {
                        self.cand_highlight -= 1;
                    } else {
                        self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                        self.cand_highlight = self.current_page_len().saturating_sub(1);
                    }
                } else {
                    self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                    self.cand_highlight = 0;
                }
                self.state_changed = true;
                Some(true)
            }
            KEY_DELETE => {
                if focused {
                    Some(self.handle_candidate_delete_or_exclude(rt))
                } else {
                    None
                }
            }
            KEY_BACKSPACE => None,
            c if (33..=126).contains(&c) => {
                let raw_ch = c as u8 as char;
                let ch = raw_ch.to_ascii_lowercase();
                if !shift && raw_ch == '-' {
                    self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                if !shift && raw_ch == '=' {
                    self.cand_page = (self.cand_page + 1) % pc;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return Some(true);
                }
                if !shift {
                    if ('1'..='5').contains(&raw_ch)
                        && !focused
                        && rt.hanyu_pinyin_config().allow_numeric_tone_input
                        && self.pinyin.can_accept_tone_digit()
                    {
                        return None;
                    }
                    let allow_sel = (focused || !raw_ch.is_ascii_alphabetic())
                        && !(caps_lock && raw_ch.is_ascii_alphabetic());
                    if allow_sel {
                        if let Some(pos) = self
                            .cand_sel_keys
                            .iter()
                            .position(|k| *k != ' ' && k.to_ascii_lowercase() == ch)
                        {
                            if pos < self.current_page_len() {
                                let global = self.cand_page * self.per_page() + pos;
                                return Some(self.apply_candidate_index(rt, global));
                            }
                            self.beep = true;
                            return Some(true);
                        }
                    }
                }
                if focused {
                    if !shift && !caps_lock && raw_ch.is_ascii_lowercase() {
                        return None;
                    }
                    if raw_ch == '<' || raw_ch == ',' {
                        self.cand_page = if self.cand_page == 0 { pc - 1 } else { self.cand_page - 1 };
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    if raw_ch == '>' || raw_ch == '.' {
                        self.cand_page = (self.cand_page + 1) % pc;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                        return Some(true);
                    }
                    self.beep = true;
                    return Some(true);
                }
                None
            }
            _ => {
                if focused {
                    Some(true)
                } else {
                    None
                }
            }
        }
    }

    fn format_phrase_save_tooltip(
        locale: &str,
        result: user_db::InlinePhraseSaveResult,
        phrase: &str,
    ) -> String {
        let loc = UiLocale::from_tag(locale);
        match result {
            user_db::InlinePhraseSaveResult::Added => format!(
                "{}{phrase}",
                loc.pick("已新增詞彙：", "已新增词汇：", "Added phrase: ")
            ),
            user_db::InlinePhraseSaveResult::AlreadyExists => format!(
                "{}{phrase}",
                loc.pick("詞彙已存在：", "词汇已存在：", "Phrase already exists: ")
            ),
            user_db::InlinePhraseSaveResult::DbError => format!(
                "{}{phrase}",
                loc.pick(
                    "無法儲存詞彙（資料庫寫入失敗）：",
                    "无法保存词汇（数据库写入失败）：",
                    "Failed to save phrase (database write error): ",
                )
            ),
        }
    }

    fn handle_candidate_delete_or_exclude(&mut self, rt: &mut EngineRuntime) -> bool {
        let ui_loc = UiLocale::from_tag(&rt.locale);
        let global_idx = self.cand_page * self.per_page() + self.cand_highlight;
        match &self.candidates {
            CandidateState::Smart(choices) => {
                let Some(choice) = choices.get(global_idx).cloned() else {
                    self.beep = true;
                    return true;
                };
                if crate::mandarin::is_special_lexicon_key(&choice.qstring) {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                if choice.span_len == 1 {
                    let same_q_count = choices
                        .iter()
                        .filter(|c| c.span_len == 1 && c.qstring == choice.qstring)
                        .count();
                    if same_q_count <= 1 {
                        self.beep = true;
                        self.tooltip = ui_loc
                            .pick(
                                "無法排斥該讀音唯一的候選字",
                                "无法排斥该读音唯一的候选字",
                                "Cannot exclude the only candidate for this reading",
                            )
                            .to_string();
                        self.state_changed = true;
                        return true;
                    }
                }
                let in_sys = rt
                    .lexicon
                    .find_unigrams(&choice.qstring)
                    .iter()
                    .any(|h| h.value == choice.text);
                let db_path = rt.user_phrase_db_path();
                let persisted = user_db::forget_or_exclude_smart_candidate(
                    &db_path,
                    &choice.qstring,
                    &choice.text,
                    in_sys,
                    &mut rt.user_cache,
                );
                self.smart
                    .unpin_matching(choice.start_slot, choice.span_len, &choice.text);
                self.smart.redecode(&rt.lexicon, &rt.user_cache);
                let new_choices = self.smart.collect_candidates(&rt.lexicon, &rt.user_cache);
                if new_choices.is_empty() {
                    self.close_candidates();
                } else {
                    self.candidates = CandidateState::Smart(new_choices);
                    let pc = self.page_count().max(1);
                    if self.cand_page >= pc {
                        self.cand_page = pc - 1;
                    }
                    let cur_len = self.current_page_len().max(1);
                    if self.cand_highlight >= cur_len {
                        self.cand_highlight = cur_len - 1;
                    }
                }
                if persisted {
                    self.tooltip = format!(
                        "{}{}",
                        ui_loc.pick(
                            "已移除／排斥候選詞：",
                            "已移除／排斥候选词：",
                            "Removed/excluded candidate: ",
                        ),
                        choice.text
                    );
                } else {
                    self.beep = true;
                    self.tooltip = format!(
                        "{}{}",
                        ui_loc.pick(
                            "已暫時移除候選詞（資料庫寫入失敗）：",
                            "已暂时移除候选词（数据库写入失败）：",
                            "Temporarily removed candidate (database write error): ",
                        ),
                        choice.text
                    );
                }
                self.state_changed = true;
                true
            }
            CandidateState::Cantonese {
                choices,
                focused,
                extra_en,
                ..
            } => {
                let was_focused = *focused;
                let kept_extra_en = extra_en.clone();
                let Some(choice) = choices.get(global_idx).cloned() else {
                    self.beep = true;
                    return true;
                };
                if choice.is_punctuation || choice.qstring.is_empty() {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                if choice.span_len == 1 {
                    let same_q_count = choices
                        .iter()
                        .filter(|c| c.span_len == 1 && c.qstring == choice.qstring)
                        .count();
                    if same_q_count <= 1 {
                        self.beep = true;
                        self.tooltip = ui_loc
                            .pick(
                                "無法排斥該讀音唯一的候選字",
                                "无法排斥该读音唯一的候选字",
                                "Cannot exclude the only candidate for this reading",
                            )
                            .to_string();
                        self.state_changed = true;
                        return true;
                    }
                }
                let target_q = choice.delete_qstring.as_deref().unwrap_or(&choice.qstring);
                let in_sys = rt
                    .lexicon
                    .find_unigrams(target_q)
                    .iter()
                    .any(|h| h.value == choice.text)
                    || target_q
                        .strip_prefix("@C:@ny:")
                        .and_then(|ny_k| {
                            rt.lexicon
                                .system_cin("Generic-NewYale-cin")
                                .map(|ny| (ny, ny_k))
                        })
                        .and_then(|(ny, ny_k)| {
                            ny.entries.get(ny_k).map(|v| v.contains(&choice.text))
                        })
                        .unwrap_or(false);
                let db_path = rt.user_phrase_db_path();
                let persisted = user_db::forget_or_exclude_smart_candidate(
                    &db_path,
                    target_q,
                    &choice.text,
                    in_sys,
                    &mut rt.user_cache,
                );
                self.cantonese.unpin_matching(
                    choice.entry_idx,
                    choice.raw_start,
                    choice.raw_end,
                    &choice.text,
                );
                self.cantonese.redecode(&rt.lexicon, &rt.user_cache);
                let new_choices = self
                    .cantonese
                    .collect_candidates(&rt.lexicon, &rt.user_cache);
                if new_choices.is_empty() && kept_extra_en.is_empty() {
                    self.close_candidates();
                } else {
                    let cfg = rt.smart_cantonese_config();
                    let new_annotations = Self::build_cantonese_annotations(rt, &cfg, &new_choices);
                    self.candidates = CandidateState::Cantonese {
                        choices: new_choices,
                        annotations: new_annotations,
                        focused: was_focused,
                        extra_en: kept_extra_en,
                    };
                    let pc = self.page_count().max(1);
                    if self.cand_page >= pc {
                        self.cand_page = pc - 1;
                    }
                    let cur_len = self.current_page_len().max(1);
                    if self.cand_highlight >= cur_len {
                        self.cand_highlight = cur_len - 1;
                    }
                }
                if persisted {
                    self.tooltip = format!(
                        "{}{}",
                        ui_loc.pick(
                            "已移除／排斥候選詞：",
                            "已移除／排斥候选词：",
                            "Removed/excluded candidate: ",
                        ),
                        choice.text
                    );
                } else {
                    self.beep = true;
                    self.tooltip = format!(
                        "{}{}",
                        ui_loc.pick(
                            "已暫時移除候選詞（資料庫寫入失敗）：",
                            "已暂时移除候选词（数据库写入失败）：",
                            "Temporarily removed candidate (database write error): ",
                        ),
                        choice.text
                    );
                }
                self.state_changed = true;
                true
            }
            CandidateState::Pinyin {
                choices,
                focused,
                extra_en,
            } => {
                let was_focused = *focused;
                let kept_extra_en = extra_en.clone();
                let Some(choice) = choices.get(global_idx).cloned() else {
                    self.beep = true;
                    return true;
                };
                if choice.qstring.is_empty() {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                if choice.span_syllables == 1 {
                    let same_q_count = choices
                        .iter()
                        .filter(|c| c.span_syllables == 1 && c.qstring == choice.qstring)
                        .count();
                    if same_q_count <= 1 {
                        self.beep = true;
                        self.tooltip = ui_loc
                            .pick(
                                "無法排斥該讀音唯一的候選字",
                                "无法排斥该读音唯一的候选字",
                                "Cannot exclude the only candidate for this reading",
                            )
                            .to_string();
                        self.state_changed = true;
                        return true;
                    }
                }
                let in_sys = rt
                    .lexicon
                    .find_unigrams(&choice.qstring)
                    .iter()
                    .any(|h| h.value == choice.text);
                let db_path = rt.user_phrase_db_path();
                let persisted = user_db::forget_or_exclude_smart_candidate(
                    &db_path,
                    &choice.qstring,
                    &choice.text,
                    in_sys,
                    &mut rt.user_cache,
                );
                let cfg = rt.hanyu_pinyin_config();
                let new_choices = self.pinyin.collect_candidates(
                    &rt.lexicon,
                    &rt.user_cache,
                    cfg.use_dynamic_frequency,
                    &cfg.use_encoding,
                    EngineRuntime::matches_encoding_filter,
                );
                if new_choices.is_empty() && kept_extra_en.is_empty() {
                    self.close_candidates();
                } else {
                    self.candidates = CandidateState::Pinyin {
                        choices: new_choices,
                        focused: was_focused,
                        extra_en: kept_extra_en,
                    };
                    let pc = self.page_count().max(1);
                    if self.cand_page >= pc {
                        self.cand_page = pc - 1;
                    }
                    let cur_len = self.current_page_len().max(1);
                    if self.cand_highlight >= cur_len {
                        self.cand_highlight = cur_len - 1;
                    }
                }
                if persisted {
                    self.tooltip = format!(
                        "{}{}",
                        ui_loc.pick(
                            "已移除／排斥候選詞：",
                            "已移除／排斥候选词：",
                            "Removed/excluded candidate: ",
                        ),
                        choice.text
                    );
                } else {
                    self.beep = true;
                    self.tooltip = format!(
                        "{}{}",
                        ui_loc.pick(
                            "已暫時移除候選詞（資料庫寫入失敗）：",
                            "已暂时移除候选词（数据库写入失败）：",
                            "Temporarily removed candidate (database write error): ",
                        ),
                        choice.text
                    );
                }
                self.state_changed = true;
                true
            }
            CandidateState::Generic {
                items,
                annotations,
                live_compose,
                module_id,
                query_key,
                is_wildcard,
            } => {
                let is_appended_en = annotations
                    .get(global_idx)
                    .map(|a| !a.is_empty())
                    .unwrap_or(false);
                let is_prefix_gap = !module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
                    && rt
                        .lookup_cin_table(module_id)
                        .map_or(false, |c| c.lookup_exact(query_key).is_empty());
                if *is_wildcard || is_appended_en || is_prefix_gap {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                let Some(cand_text) = items.get(global_idx).cloned() else {
                    self.beep = true;
                    return true;
                };
                let mod_id = module_id.clone();
                let qk = query_key.clone();
                let live = *live_compose;
                let prev_page = self.cand_page;
                let prev_highlight = self.cand_highlight;
                let db_path = rt.user_phrase_db_path();
                let persisted = user_db::remove_generic_candidate_order(
                    &db_path,
                    &mod_id,
                    &qk,
                    &cand_text,
                    &mut rt.user_cache,
                );
                if let Some(cin) = rt.lookup_cin_table(&mod_id) {
                    let cfg = rt.generic_im_config(&mod_id);
                    if !self.generic_keys.is_empty() {
                        self.compose_generic(rt, &mod_id, &cin, &cfg, false, live);
                    } else {
                        let limit = if live { 128 } else { 256 };
                        let (new_items, wc) =
                            rt.lookup_generic_candidates(&mod_id, &cin, &cfg, &qk, limit, false);
                        if new_items.is_empty() {
                            self.close_candidates();
                        } else {
                            self.candidates = CandidateState::Generic {
                                items: new_items,
                                annotations: Vec::new(),
                                live_compose: live,
                                module_id: mod_id,
                                query_key: qk,
                                is_wildcard: wc,
                            };
                        }
                    }
                    if self.candidates.is_visible() {
                        let pc = self.page_count().max(1);
                        self.cand_page = prev_page.min(pc - 1);
                        let cur_len = self.current_page_len().max(1);
                        self.cand_highlight = prev_highlight.min(cur_len - 1);
                    }
                }
                if persisted {
                    self.tooltip = format!(
                        "{}{cand_text}",
                        ui_loc.pick(
                            "已重設候選字排序：",
                            "已重置候选字排序：",
                            "Reset candidate order: ",
                        )
                    );
                } else {
                    self.beep = true;
                    self.tooltip = format!(
                        "{}{cand_text}",
                        ui_loc.pick(
                            "已暫時重設排序（資料庫寫入失敗）：",
                            "已暂时重置排序（数据库写入失败）：",
                            "Temporarily reset order (database write error): ",
                        )
                    );
                }
                self.state_changed = true;
                true
            }
            _ => {
                self.beep = true;
                self.state_changed = true;
                true
            }
        }
    }

    fn handle_smart_cantonese_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.smart_cantonese_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        // 1. Ctrl+0 / Ctrl+1: full punctuation list popup
        if ctrl && !alt && matches!(key_code, 48 | 49) {
            if rt.lexicon.has_unigrams("_punctuation_list") {
                let items: Vec<String> = rt
                    .lexicon
                    .find_unigrams("_punctuation_list")
                    .into_iter()
                    .map(|h| h.value.to_string())
                    .collect();
                if !items.is_empty() {
                    if !self.cantonese.is_empty() {
                        let text = self.cantonese.full_text();
                        self.cantonese.clear();
                        self.finalize_commit(rt, &text);
                    }
                    self.candidates = CandidateState::Traditional(items);
                    self.cand_sel_keys = cfg.selection_keys.clone();
                    self.cand_page = 0;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
            }
            return false;
        }

        // 1b. Ctrl+2..6 while composing: 1-key quick save of the 2..6 Cantonese syllables preceding cursor
        if ctrl && !alt && !shift && (50..=54).contains(&key_code) && !self.cantonese.is_empty() {
            let span = (key_code - 48) as usize;
            if let Some((q, phrase)) = self.cantonese.quick_phrase_before_cursor(span, &rt.lexicon) {
                let db_path = rt.user_phrase_db_path();
                let res = user_db::add_user_unigram_inline(&db_path, &q, &phrase, &mut rt.user_cache);
                match res {
                    user_db::InlinePhraseSaveResult::Added
                    | user_db::InlinePhraseSaveResult::AlreadyExists => {
                        self.cantonese.pin_quick_phrase_before_cursor(span, &phrase);
                    }
                    user_db::InlinePhraseSaveResult::DbError => {
                        self.beep = true;
                    }
                }
                self.tooltip = Self::format_phrase_save_tooltip(&rt.locale, res, &phrase);
                self.cantonese.redecode(&rt.lexicon, &rt.user_cache);
                self.refresh_cantonese_live_candidates(rt, false);
                self.state_changed = true;
                return true;
            }
            self.beep = true;
            self.state_changed = true;
            return true;
        }

        // 2. Navigation / editing keys
        match key_code {
            KEY_BACKSPACE => {
                if self.cantonese.backspace(&rt.lexicon, &rt.user_cache) {
                    self.refresh_cantonese_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                if !self.cantonese.is_empty() {
                    if self.cantonese.is_marking() {
                        self.cantonese.cancel_mark();
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_DELETE => {
                if self.cantonese.delete_forward(&rt.lexicon, &rt.user_cache) {
                    self.refresh_cantonese_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                if !self.cantonese.is_empty() {
                    if self.cantonese.is_marking() {
                        self.cantonese.cancel_mark();
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_ESC => {
                if self.cantonese.is_marking() {
                    self.cantonese.cancel_mark();
                    self.refresh_cantonese_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                if !self.cantonese.is_empty() {
                    if cfg.clear_composing_text_with_esc {
                        self.cantonese.clear();
                        self.close_candidates();
                        self.state_changed = true;
                    } else {
                        self.beep = true;
                    }
                    return true;
                }
                return false;
            }
            KEY_TAB if !ctrl && !alt => {
                if !self.cantonese.is_empty() {
                    match self
                        .cantonese
                        .toggle_forced_break_at_cursor(&rt.lexicon, &rt.user_cache)
                    {
                        Some(_) => {
                            self.tooltip.clear();
                            self.refresh_cantonese_live_candidates(rt, false);
                            self.state_changed = true;
                        }
                        None => {
                            self.beep = true;
                            self.state_changed = true;
                        }
                    }
                    return true;
                }
                return false;
            }
            KEY_LEFT => {
                if !self.cantonese.is_empty() {
                    self.cantonese.move_left(shift);
                    if shift {
                        self.close_candidates();
                        self.update_cantonese_mark_tooltip(&rt.lexicon, &rt.locale);
                    } else {
                        self.refresh_cantonese_live_candidates(rt, false);
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_RIGHT => {
                if !self.cantonese.is_empty() {
                    self.cantonese.move_right(shift);
                    if shift {
                        self.close_candidates();
                        self.update_cantonese_mark_tooltip(&rt.lexicon, &rt.locale);
                    } else {
                        self.refresh_cantonese_live_candidates(rt, false);
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_HOME => {
                if !self.cantonese.is_empty() {
                    self.cantonese.move_home();
                    self.refresh_cantonese_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_END => {
                if !self.cantonese.is_empty() {
                    self.cantonese.move_end();
                    self.refresh_cantonese_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_DOWN => {
                if !self.cantonese.is_empty() {
                    self.refresh_cantonese_live_candidates(rt, true);
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_RETURN => {
                if self.cantonese.is_marking() && !shift && !ctrl && !alt {
                    if let Some((q, phrase)) = self.cantonese.marked_phrase_and_qstring(&rt.lexicon)
                    {
                        let db_path = rt.user_phrase_db_path();
                        let res = user_db::add_user_unigram_inline(
                            &db_path,
                            &q,
                            &phrase,
                            &mut rt.user_cache,
                        );
                        if matches!(res, user_db::InlinePhraseSaveResult::DbError) {
                            self.beep = true;
                        }
                        self.tooltip = Self::format_phrase_save_tooltip(&rt.locale, res, &phrase);
                        self.cantonese.cancel_mark();
                        self.cantonese.redecode(&rt.lexicon, &rt.user_cache);
                        self.refresh_cantonese_live_candidates(rt, false);
                        self.state_changed = true;
                        return true;
                    }
                    self.cantonese.cancel_mark();
                    self.refresh_cantonese_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                if self.cantonese.is_marking() {
                    self.cantonese.cancel_mark();
                }
                if !self.cantonese.is_empty() {
                    // Shift + Enter commits the raw typed ASCII (e.g. `github`, `foo.bar`);
                    // plain Enter commits the composed Chinese sentence (classic KeyKey muscle memory).
                    let text = if shift && !ctrl && !alt {
                        self.cantonese.raw_ascii_text()
                    } else {
                        self.cantonese.full_text()
                    };
                    self.cantonese.clear();
                    self.close_candidates();
                    self.finalize_commit(rt, &text);
                    return true;
                }
                return false;
            }
            KEY_SPACE => {
                if !self.cantonese.is_empty() {
                    if !cfg.use_space_as_first_candidate
                        || cfg.show_candidate_list_with_space
                        || self.cantonese.is_cursor_before_end()
                    {
                        self.refresh_cantonese_live_candidates(rt, true);
                        if self.candidates.is_visible() {
                            self.state_changed = true;
                            return true;
                        }
                    }
                    let text = self.cantonese.full_text();
                    self.cantonese.clear();
                    self.close_candidates();
                    self.finalize_commit(rt, &text);
                    return true;
                }
                return false;
            }
            _ => {}
        }

        if !(33..=126).contains(&key_code) {
            return self.is_composing();
        }
        let ch = key_code as u8 as char;

        // Numpad passthrough (`MOD_NUMLOCK`): pass through when idle (`RPCService.cpp:584-595`),
        // insert literal inline when composing.
        if numlock && !ctrl && !alt {
            if self.cantonese.is_empty() {
                return false;
            }
            self.insert_or_commit_cantonese_literal(rt, None, ch.to_string(), ch.to_string(), false);
            return true;
        }

        // Shift + Letter / Caps Lock ON + Letter -> direct/inline English passthrough
        if (shift || caps_lock) && !ctrl && !alt && ch.is_ascii_alphabetic() {
            let out_ch = Self::resolve_direct_alpha_case(
                ch,
                shift,
                caps_lock,
                cfg.shift_key_always_commit_uppercase,
            );
            let raw_ascii = if shift ^ caps_lock {
                ch.to_ascii_uppercase()
            } else {
                ch.to_ascii_lowercase()
            };
            self.insert_or_commit_cantonese_literal(
                rt,
                None,
                out_ch.to_string(),
                raw_ascii.to_string(),
                false,
            );
            return true;
        }

        // Unshifted lowercase Latin letter -> continuous Cantonese phonetic decoding + live candidates
        if !ctrl && !alt && !shift && !caps_lock && ch.is_ascii_lowercase() {
            let prev_raw_for_en = if rt.is_english_translation_enabled()
                && !self.cantonese.is_marking()
                && !self.cantonese.is_cursor_before_end()
                && !self.cantonese.is_active_clause_all_pinned()
                && !self
                    .cantonese
                    .segments()
                    .iter()
                    .any(|s| s.is_literal || s.is_punctuation)
            {
                let r = self.cantonese.raw_ascii_text();
                if r.bytes().all(|b| b.is_ascii_lowercase()) {
                    Some(format!("{r}{ch}"))
                } else {
                    None
                }
            } else {
                None
            };
            let ov = self
                .cantonese
                .insert_key_char(ch, &rt.lexicon, &rt.user_cache);
            if !ov.is_empty() {
                self.finalize_commit(rt, &ov);
            }
            if let Some(raw_en) = prev_raw_for_en {
                let segs = self.cantonese.segments();
                let canto_failed = self.cantonese.has_incomplete_tail()
                    && self
                        .cantonese
                        .collect_candidates(&rt.lexicon, &rt.user_cache)
                        .is_empty();
                let dead_incomplete_tail = segs.iter().any(|s| {
                    s.is_incomplete && !cantonese::is_valid_cantonese_prefix(cfg.scheme, &s.text)
                });
                let has_full_span_canto_segment = segs.len() == 1
                    && !segs[0].is_incomplete
                    && !segs[0].is_literal
                    && !segs[0].is_punctuation;
                let exact_en_on_non_phrase_canto = raw_en.len() >= 4
                    && !has_full_span_canto_segment
                    && !rt
                        .lookup_english_translation_candidates(&raw_en, false, 1)
                        .is_empty();
                if ((canto_failed || dead_incomplete_tail)
                    && rt.has_english_translation_prefix(&raw_en))
                    || exact_en_on_non_phrase_canto
                {
                    self.cantonese.clear();
                    self.english_fallback_keys = raw_en;
                    self.refresh_english_fallback_candidates(rt);
                    self.state_changed = true;
                    return true;
                }
            }
            self.refresh_cantonese_live_candidates(rt, false);
            self.state_changed = true;
            return true;
        }

        // Apostrophe `'` while composing -> explicit syllable separator
        if !ctrl && !alt && !shift && ch == '\'' && !self.cantonese.is_empty() {
            let ov = self
                .cantonese
                .insert_key_char('\'', &rt.lexicon, &rt.user_cache);
            if !ov.is_empty() {
                self.finalize_commit(rt, &ov);
            }
            self.refresh_cantonese_live_candidates(rt, false);
            self.state_changed = true;
            return true;
        }

        // Tone digit (`1..=6` for Yale/Jyutping, `1..=9` for SidneyLau/EduHK) when AllowNumericToneInput=true
        if !ctrl && !alt && !shift && ch.is_ascii_digit() {
            if cfg.allow_numeric_tone_input && self.cantonese.can_accept_tone_digit(ch) {
                let ov = self
                    .cantonese
                    .insert_key_char(ch, &rt.lexicon, &rt.user_cache);
                if !ov.is_empty() {
                    self.finalize_commit(rt, &ov);
                }
                self.refresh_cantonese_live_candidates(rt, false);
                self.state_changed = true;
                return true;
            }
            if self.cantonese.is_empty() {
                return false;
            }
            self.insert_or_commit_cantonese_literal(rt, None, ch.to_string(), ch.to_string(), false);
            return true;
        }

        // Chinese punctuation: Ctrl+punctuation (`_ctrl_*`) and Ctrl+Alt+punctuation (`_ctrl_opt_*`) first,
        // then unshifted/shifted full-width punctuation.
        if ctrl {
            if let Some(punct_q) =
                self.resolve_smart_punctuation_key(rt, KeyboardLayout::Standard, ch, true, alt)
            {
                let fb = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .first()
                    .map(|h| h.value.to_string())
                    .unwrap_or_else(|| ch.to_string());
                self.insert_or_commit_cantonese_literal(
                    rt,
                    Some(punct_q),
                    fb,
                    ch.to_string(),
                    true,
                );
                return true;
            }
            return self.is_composing();
        }
        if !alt {
            if !cfg.use_override_table.is_empty() {
                if let Some(ov) = rt.lookup_cin_table(&cfg.use_override_table) {
                    let ov_items = ov.lookup_exact(&ch.to_string());
                    if let Some(first) = ov_items.first() {
                        let pq = match first.as_str() {
                            "，" => Some("_punctuation_<".to_string()),
                            "。" => Some("_punctuation_>".to_string()),
                            _ => None,
                        };
                        let is_punct = !first.is_ascii();
                        self.insert_or_commit_cantonese_literal(
                            rt,
                            pq,
                            first.clone(),
                            ch.to_string(),
                            is_punct,
                        );
                        return true;
                    }
                    if self.cantonese.is_empty() {
                        return false;
                    }
                    self.insert_or_commit_cantonese_literal(
                        rt,
                        None,
                        ch.to_string(),
                        ch.to_string(),
                        false,
                    );
                    return true;
                }
            }
            let fw_punct: Option<(&str, &str)> = match ch {
                ',' => Some(("，", "_punctuation_<")),
                '.' => Some(("。", "_punctuation_>")),
                ';' => Some(("；", "_punctuation_;")),
                ':' => Some(("：", "_punctuation_:")),
                '?' => Some(("？", "_punctuation_?")),
                '!' => Some(("！", "_punctuation_!")),
                '(' => Some(("（", "_punctuation_(")),
                ')' => Some(("）", "_punctuation_)")),
                '[' => Some(("「", "_ctrl_[")),
                ']' => Some(("」", "_ctrl_]")),
                '{' => Some(("『", "_punctuation_{")),
                '}' => Some(("』", "_punctuation_}")),
                '<' => Some(("《", "_punctuation_{")),
                '>' => Some(("》", "_punctuation_}")),
                '\\' => Some(("、", "_punctuation_\\")),
                _ => None,
            };
            if let Some((p, pq)) = fw_punct {
                self.insert_or_commit_cantonese_literal(
                    rt,
                    Some(pq.to_string()),
                    p.to_string(),
                    ch.to_string(),
                    true,
                );
                return true;
            }
            if let Some(punct_q) =
                self.resolve_smart_punctuation_key(rt, KeyboardLayout::Standard, ch, false, false)
            {
                let fb = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .first()
                    .map(|h| h.value.to_string())
                    .unwrap_or_else(|| ch.to_string());
                self.insert_or_commit_cantonese_literal(
                    rt,
                    Some(punct_q),
                    fb,
                    ch.to_string(),
                    true,
                );
                return true;
            }
            if self.cantonese.is_empty() {
                return false;
            }
            self.insert_or_commit_cantonese_literal(rt, None, ch.to_string(), ch.to_string(), false);
            return true;
        }

        self.is_composing()
    }

    fn update_cantonese_mark_tooltip(&mut self, lexicon: &LexiconStore, locale: &str) {
        let ui_loc = UiLocale::from_tag(locale);
        if let Some((_, phrase)) = self.cantonese.marked_phrase_and_qstring(lexicon) {
            self.tooltip = match ui_loc {
                UiLocale::ZhHk => format!("正在選取字詞組：「{phrase}」，請按 Enter 加入詞庫"),
                UiLocale::ZhCn => format!("正在选取字词组：“{phrase}”，请按 Enter 加入词库"),
                UiLocale::En => format!("Selected phrase \"{phrase}\" — press Enter to save"),
            };
        } else if let Some((_, text)) = self.cantonese.marked_preview_text() {
            self.tooltip = match ui_loc {
                UiLocale::ZhHk => format!("選取範圍：「{text}」（需 2～6 個中文字才可加入詞庫）"),
                UiLocale::ZhCn => format!("选取范围：“{text}”（需 2～6 个中文字才可加入词库）"),
                UiLocale::En => format!("Selection \"{text}\" (select 2–6 Chinese characters to save)"),
            };
        }
    }

    fn insert_or_commit_cantonese_literal(
        &mut self,
        rt: &mut EngineRuntime,
        punct_qstring: Option<String>,
        text: String,
        raw_text: String,
        is_punctuation: bool,
    ) {
        if self.cantonese.is_empty() {
            self.finalize_commit(rt, &text);
        } else {
            let q = punct_qstring
                .unwrap_or_else(|| format!("{}{text}", crate::mandarin::PASSTHRU_KEY_PREFIX));
            let ov = self.cantonese.insert_literal_slot(
                q,
                text,
                raw_text,
                is_punctuation,
                &rt.lexicon,
                &rt.user_cache,
            );
            if !ov.is_empty() {
                self.finalize_commit(rt, &ov);
            }
            self.refresh_cantonese_live_candidates(rt, false);
            self.state_changed = true;
        }
    }

    fn pinyin_punctuation_for_key(
        rt: &EngineRuntime,
        cfg: &HanyuPinyinConfig,
        ch: char,
    ) -> Option<String> {
        if !cfg.use_override_table.is_empty() {
            if let Some(ov) = rt.lookup_cin_table(&cfg.use_override_table) {
                if let Some(first) = ov.lookup_exact(&ch.to_string()).first() {
                    return Some(first.clone());
                }
            }
        }
        Self::generic_chinese_punctuation(ch)
    }

    fn handle_hanyu_pinyin_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.hanyu_pinyin_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        // 1. Ctrl+0 / Ctrl+1: full punctuation list popup
        if ctrl && !alt && matches!(key_code, 48 | 49) {
            if rt.lexicon.has_unigrams("_punctuation_list") {
                let items: Vec<String> = rt
                    .lexicon
                    .find_unigrams("_punctuation_list")
                    .into_iter()
                    .map(|h| h.value.to_string())
                    .collect();
                if !items.is_empty() {
                    if !self.pinyin.is_empty() {
                        let full = self.pinyin.resolve_full_buffer(
                            &rt.lexicon,
                            &rt.user_cache,
                            cfg.use_dynamic_frequency,
                            &cfg.use_encoding,
                            EngineRuntime::matches_encoding_filter,
                        );
                        self.pinyin.clear();
                        self.finalize_commit(rt, &full);
                    }
                    self.candidates = CandidateState::Traditional(items);
                    self.cand_sel_keys = cfg.selection_keys.clone();
                    self.cand_page = 0;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
            }
            return false;
        }

        // 2. Navigation / editing keys
        match key_code {
            KEY_BACKSPACE => {
                if !self.pinyin.is_empty() {
                    self.pinyin.backspace();
                    self.refresh_pinyin_live_candidates(rt, false);
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_ESC => {
                if !self.pinyin.is_empty() {
                    if cfg.clear_composing_text_with_esc {
                        self.pinyin.clear();
                    }
                    self.close_candidates();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_RETURN => {
                if !self.pinyin.is_empty() {
                    let raw = self.pinyin.raw_ascii_text();
                    self.pinyin.clear();
                    self.close_candidates();
                    self.finalize_commit(rt, &raw);
                    return true;
                }
                return false;
            }
            KEY_SPACE => {
                if !self.pinyin.is_empty() {
                    if !cfg.use_space_as_first_candidate {
                        self.refresh_pinyin_live_candidates(rt, true);
                        if self.candidates.is_visible() && self.page_count() > 1 {
                            self.state_changed = true;
                            return true;
                        }
                    }
                    let cands = self.pinyin.collect_candidates(
                        &rt.lexicon,
                        &rt.user_cache,
                        cfg.use_dynamic_frequency,
                        &cfg.use_encoding,
                        EngineRuntime::matches_encoding_filter,
                    );
                    if let Some(first) = cands.first() {
                        if cfg.use_dynamic_frequency && !first.qstring.is_empty() {
                            let db_path = rt.user_phrase_db_path();
                            user_db::record_cantonese_candidate_choice(
                                &db_path,
                                &first.qstring,
                                &first.text,
                                &mut rt.user_cache,
                            );
                        }
                        self.pinyin.consume_prefix_bytes(first.consume_raw_bytes);
                        self.close_candidates();
                        self.finalize_commit(rt, &first.text);
                        if !self.pinyin.is_empty() {
                            self.refresh_pinyin_live_candidates(rt, false);
                        }
                    } else {
                        self.beep = true;
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_TAB => {
                if !self.pinyin.is_empty() {
                    if self.pinyin.cycle_tab_tone() {
                        self.refresh_pinyin_live_candidates(rt, false);
                    } else {
                        self.beep = true;
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_DOWN => {
                if !self.pinyin.is_empty() {
                    self.refresh_pinyin_live_candidates(rt, true);
                    if !self.candidates.is_visible() {
                        self.beep = true;
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_UP | KEY_PAGE_DOWN | KEY_PAGE_UP | KEY_LEFT | KEY_RIGHT | KEY_HOME
            | KEY_END | KEY_DELETE => {
                if !self.pinyin.is_empty() {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            _ => {}
        }

        if !(33..=126).contains(&key_code) {
            return !self.pinyin.is_empty();
        }
        let ch = key_code as u8 as char;

        // Numpad keys pass through when idle; when composing without panel, discard/commit raw char.
        if numlock && !ctrl && !alt {
            if self.pinyin.is_empty() {
                return false;
            }
            self.beep = true;
            self.state_changed = true;
            return true;
        }

        // Shift+Letter or CapsLock+Letter commits English directly.
        if (shift || caps_lock) && !ctrl && !alt && ch.is_ascii_alphabetic() {
            if !self.pinyin.is_empty() {
                let full = self.pinyin.resolve_full_buffer(
                    &rt.lexicon,
                    &rt.user_cache,
                    cfg.use_dynamic_frequency,
                    &cfg.use_encoding,
                    EngineRuntime::matches_encoding_filter,
                );
                self.pinyin.clear();
                self.close_candidates();
                self.finalize_commit(rt, &full);
                self.close_candidates();
            }
            let out_ch = Self::resolve_direct_alpha_case(
                ch,
                shift,
                caps_lock,
                cfg.shift_key_always_commit_uppercase,
            );
            self.finalize_commit(rt, &out_ch.to_string());
            return true;
        }

        // Lowercase Hanyu Pinyin letters (strict 《漢語拼音方案》 validation — rejects jv/qv/xv/nh/xg/bare i,u,v).
        if !ctrl && !alt && !shift && !caps_lock && ch.is_ascii_lowercase() {
            if self.pinyin.push_letter(ch) {
                self.refresh_pinyin_live_candidates(rt, false);
            } else if rt.is_english_translation_enabled() {
                let raw_en = format!("{}{ch}", self.pinyin.raw_ascii_text());
                if raw_en.len() <= BLENDED_MAX_KEY_LEN
                    && raw_en.bytes().all(|b| b.is_ascii_lowercase())
                    && rt.has_english_translation_prefix(&raw_en)
                {
                    self.pinyin.clear();
                    self.english_fallback_keys = raw_en;
                    self.refresh_english_fallback_candidates(rt);
                } else {
                    self.beep = true;
                }
            } else {
                self.beep = true;
            }
            self.state_changed = true;
            return true;
        }

        // Syllable separator `'` (`隔音符號`, e.g. `xi'an`, `qi'e`, `pi'ao`) while composing.
        if !ctrl && !alt && !shift && ch == '\'' && !self.pinyin.is_empty() {
            if self.pinyin.push_apostrophe() {
                self.refresh_pinyin_live_candidates(rt, false);
            } else {
                self.beep = true;
            }
            self.state_changed = true;
            return true;
        }

        // Numeric tone digit `1..5` when opt-in `AllowNumericToneInput` is active.
        if !ctrl && !alt && !shift && ch.is_ascii_digit() {
            if self.pinyin.is_empty() {
                return false;
            }
            if cfg.allow_numeric_tone_input
                && ('1'..='5').contains(&ch)
                && self.pinyin.push_tone_digit(ch)
            {
                self.refresh_pinyin_live_candidates(rt, false);
            } else {
                self.beep = true;
            }
            self.state_changed = true;
            return true;
        }

        if ctrl {
            if let Some(punct_q) =
                self.resolve_smart_punctuation_key(rt, KeyboardLayout::Standard, ch, true, alt)
            {
                let fb = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .first()
                    .map(|h| h.value.to_string())
                    .unwrap_or_else(|| ch.to_string());
                if !self.pinyin.is_empty() {
                    self.pinyin.clear();
                    self.close_candidates();
                }
                self.finalize_commit(rt, &fb);
                return true;
            }
            if !self.pinyin.is_empty() {
                self.beep = true;
                self.state_changed = true;
                return true;
            }
            return false;
        }

        // HK Traditional Chinese punctuation (`[`/`]` -> `「`/`」`, `{`/`}` -> `『`/`』`, `,` -> `，`, `.` -> `。`).
        if !alt {
            if let Some(punct) = Self::pinyin_punctuation_for_key(rt, &cfg, ch) {
                if self.pinyin.is_empty() {
                    self.finalize_commit(rt, &punct);
                    return true;
                }
                let cands = self.pinyin.collect_candidates(
                    &rt.lexicon,
                    &rt.user_cache,
                    cfg.use_dynamic_frequency,
                    &cfg.use_encoding,
                    EngineRuntime::matches_encoding_filter,
                );
                if !cands.is_empty() {
                    let full = self.pinyin.resolve_full_buffer(
                        &rt.lexicon,
                        &rt.user_cache,
                        cfg.use_dynamic_frequency,
                        &cfg.use_encoding,
                        EngineRuntime::matches_encoding_filter,
                    );
                    let start_len = self.committed.len();
                    self.pinyin.clear();
                    self.close_candidates();
                    self.finalize_commit(rt, &full);
                    self.close_candidates();
                    self.finalize_commit(rt, &punct);
                    if self.committed.len() > start_len {
                        self.last_committed = self.committed[start_len..].to_string();
                    }
                    return true;
                }
                self.beep = true;
                self.state_changed = true;
                return true;
            }
            if !self.pinyin.is_empty() {
                self.beep = true;
                self.state_changed = true;
                return true;
            }
            return false;
        }

        !self.pinyin.is_empty()
    }

    fn handle_smart_mandarin_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.smart_mandarin_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        // 1. Ctrl+0 / Ctrl+1: full punctuation list popup
        if ctrl && !alt && matches!(key_code, 48 | 49) {
            if self.bpmf.is_empty() {
                if rt.lexicon.has_unigrams("_punctuation_list") {
                    let ov = self.smart.insert_slot(
                        "_punctuation_list".to_string(),
                        "，".to_string(),
                        &rt.lexicon,
                        &rt.user_cache,
                    );
                    if !ov.is_empty() {
                        self.finalize_commit(rt, &ov);
                    }
                    let choices = self
                        .smart
                        .collect_candidates(&rt.lexicon, &rt.user_cache);
                    if !choices.is_empty() {
                        self.candidates = CandidateState::Smart(choices);
                        self.cand_sel_keys = cfg.selection_keys.clone();
                        self.cand_page = 0;
                        self.cand_highlight = 0;
                    }
                    self.state_changed = true;
                    return true;
                }
            }
            return false;
        }

        // 1b. Ctrl+2..6 while composing: 1-key quick save of the 2..6 syllables preceding cursor
        if ctrl && !alt && !shift && (50..=54).contains(&key_code) && !self.smart.is_empty() {
            if !self.bpmf.is_empty() {
                self.beep = true;
                self.state_changed = true;
                return true;
            }
            let span = (key_code - 48) as usize;
            if let Some((q, phrase)) = self.smart.quick_phrase_before_cursor(span) {
                let db_path = rt.user_phrase_db_path();
                let res = user_db::add_user_unigram_inline(&db_path, &q, &phrase, &mut rt.user_cache);
                match res {
                    user_db::InlinePhraseSaveResult::Added
                    | user_db::InlinePhraseSaveResult::AlreadyExists => {
                        self.smart.pin_quick_phrase_before_cursor(span, &phrase);
                    }
                    user_db::InlinePhraseSaveResult::DbError => {
                        self.beep = true;
                    }
                }
                self.tooltip = Self::format_phrase_save_tooltip(&rt.locale, res, &phrase);
                self.smart.redecode(&rt.lexicon, &rt.user_cache);
                self.state_changed = true;
                return true;
            }
            self.beep = true;
            self.state_changed = true;
            return true;
        }

        // 2. Navigation / editing keys when composing
        match key_code {
            KEY_BACKSPACE => {
                if !self.bpmf.is_empty() {
                    self.bpmf.backspace();
                    self.state_changed = true;
                    return true;
                }
                if self.smart.backspace(&rt.lexicon, &rt.user_cache) {
                    self.state_changed = true;
                    return true;
                }
                if !self.smart.is_empty() {
                    if self.smart.is_marking() {
                        self.smart.cancel_mark();
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_DELETE => {
                if !self.bpmf.is_empty() {
                    self.bpmf.clear();
                    self.state_changed = true;
                    return true;
                }
                if self.smart.delete_forward(&rt.lexicon, &rt.user_cache) {
                    self.state_changed = true;
                    return true;
                }
                if !self.smart.is_empty() {
                    if self.smart.is_marking() {
                        self.smart.cancel_mark();
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_ESC => {
                if !self.bpmf.is_empty() {
                    self.bpmf.clear();
                    self.state_changed = true;
                    return true;
                }
                if self.smart.is_marking() {
                    self.smart.cancel_mark();
                    self.state_changed = true;
                    return true;
                }
                if !self.smart.is_empty() {
                    if cfg.clear_composing_text_with_esc {
                        self.smart.clear();
                        self.state_changed = true;
                    } else {
                        self.beep = true;
                    }
                    return true;
                }
                return false;
            }
            KEY_TAB if !ctrl && !alt => {
                if !self.bpmf.is_empty() {
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                if !self.smart.is_empty() {
                    match self
                        .smart
                        .toggle_forced_break_at_cursor(&rt.lexicon, &rt.user_cache)
                    {
                        Some(_) => {
                            self.tooltip.clear();
                            self.state_changed = true;
                        }
                        None => {
                            self.beep = true;
                            self.state_changed = true;
                        }
                    }
                    return true;
                }
                return false;
            }
            KEY_LEFT => {
                if !self.bpmf.is_empty() {
                    return true;
                }
                if !self.smart.is_empty() {
                    self.smart.move_left(shift);
                    if shift {
                        self.update_mark_mode_tooltip(&rt.locale);
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_RIGHT => {
                if !self.bpmf.is_empty() {
                    return true;
                }
                if !self.smart.is_empty() {
                    self.smart.move_right(shift);
                    if shift {
                        self.update_mark_mode_tooltip(&rt.locale);
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_HOME => {
                if !self.smart.is_empty() {
                    self.smart.move_home();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_END => {
                if !self.smart.is_empty() {
                    self.smart.move_end();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_DOWN => {
                if self.bpmf.is_empty() && !self.smart.is_empty() {
                    let choices = self
                        .smart
                        .collect_candidates(&rt.lexicon, &rt.user_cache);
                    if !choices.is_empty() {
                        self.candidates = CandidateState::Smart(choices);
                        self.cand_sel_keys = cfg.selection_keys.clone();
                        self.cand_page = 0;
                        self.cand_highlight = 0;
                        self.state_changed = true;
                    }
                    return true;
                }
                return !self.bpmf.is_empty();
            }
            KEY_RETURN => {
                if !self.bpmf.is_empty() {
                    self.bpmf.clear();
                    self.state_changed = true;
                    return true;
                }
                if self.smart.is_marking() && !shift && !ctrl && !alt {
                    if let Some((q, phrase)) = self.smart.marked_phrase_and_qstring() {
                        let db_path = rt.user_phrase_db_path();
                        let res = user_db::add_user_unigram_inline(
                            &db_path,
                            &q,
                            &phrase,
                            &mut rt.user_cache,
                        );
                        if matches!(res, user_db::InlinePhraseSaveResult::DbError) {
                            self.beep = true;
                        }
                        self.tooltip = Self::format_phrase_save_tooltip(&rt.locale, res, &phrase);
                        self.smart.cancel_mark();
                        self.smart.redecode(&rt.lexicon, &rt.user_cache);
                        self.state_changed = true;
                        return true;
                    }
                    self.smart.cancel_mark();
                    self.state_changed = true;
                    return true;
                }
                if self.smart.is_marking() {
                    self.smart.cancel_mark();
                }
                if !self.smart.is_empty() {
                    let text = self.smart.full_text();
                    self.smart.clear();
                    self.finalize_commit(rt, &text);
                    return true;
                }
                return false;
            }
            KEY_SPACE => {
                if !self.bpmf.is_empty() {
                    // Tone-1 finalization: record pressed Space in raw_keys before consuming bpmf
                    // (cleared automatically if the syllable is invalid and rejected on error beep).
                    self.bpmf.push_raw_key(' ');
                    return self.commit_current_smart_syllable(rt);
                }
                if !self.smart.is_empty() {
                    if cfg.show_candidate_list_with_space {
                        let choices = self
                            .smart
                            .collect_candidates(&rt.lexicon, &rt.user_cache);
                        if !choices.is_empty() {
                            self.candidates = CandidateState::Smart(choices);
                            self.cand_sel_keys = cfg.selection_keys.clone();
                            self.cand_page = 0;
                            self.cand_highlight = 0;
                            self.state_changed = true;
                        }
                    } else {
                        let text = self.smart.full_text();
                        self.smart.clear();
                        self.finalize_commit(rt, &text);
                    }
                    return true;
                }
                return false;
            }
            _ => {}
        }

        // Printable ASCII keys
        if !(33..=126).contains(&key_code) {
            return self.is_composing();
        }
        let ch = key_code as u8 as char;

        // 2b. Numpad digits/operators (`MOD_NUMLOCK`) pass through when idle (`RPCService.cpp:584-595`),
        // and insert as literal ASCII inline when composing, even in Standard Bopomofo where top-row
        // `0..9` are phonetic keys.
        if numlock && !ctrl && !alt {
            if self.bpmf.is_empty() && self.smart.is_empty() {
                return false;
            }
            self.finalize_or_clear_pending_bpmf(rt);
            self.insert_or_commit_passthrough_char(rt, ch);
            return true;
        }

        // 3. Hsu layout 'q' opens candidate popup when reading is empty and composer non-empty
        if !ctrl && !alt && !shift && !caps_lock && cfg.layout == KeyboardLayout::Hsu && ch == 'q' {
            if self.bpmf.is_empty() && !self.smart.is_empty() {
                let choices = self
                    .smart
                    .collect_candidates(&rt.lexicon, &rt.user_cache);
                if !choices.is_empty() {
                    self.candidates = CandidateState::Smart(choices);
                    self.cand_sel_keys = cfg.selection_keys.clone();
                    self.cand_page = 0;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
            }
        }

        // 4. Shifted / Ctrl punctuation check FIRST (preserves Shifted ASCII contract: '<' -> '，', not 'ㄝ'!)
        if ctrl || shift {
            if let Some(punct_q) = self.resolve_smart_punctuation_key(rt, cfg.layout, ch, ctrl, alt)
            {
                if !self.bpmf.is_empty() {
                    let _ = self.commit_current_smart_syllable(rt);
                }
                let fb = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .first()
                    .map(|h| h.value.to_string())
                    .unwrap_or_else(|| ch.to_string());
                let raw_punct = if !ctrl && !alt {
                    ch.to_string()
                } else {
                    String::new()
                };
                let ov = self
                    .smart
                    .insert_slot_with_raw(punct_q, fb, raw_punct, &rt.lexicon, &rt.user_cache);
                if !ov.is_empty() {
                    self.finalize_commit(rt, &ov);
                }
                self.state_changed = true;
                return true;
            }
            // Shift + Letter in Chinese mode (when not mapped to punctuation):
            // insert inline passthrough char when composing, or direct commit when idle.
            if shift && !ctrl && !alt && ch.is_ascii_alphabetic() {
                self.finalize_or_clear_pending_bpmf(rt);
                let out_ch = Self::resolve_direct_alpha_case(
                    ch,
                    shift,
                    caps_lock,
                    cfg.shift_key_always_commit_uppercase,
                );
                let raw_ascii = if shift ^ caps_lock {
                    ch.to_ascii_uppercase()
                } else {
                    ch.to_ascii_lowercase()
                };
                self.insert_or_commit_passthrough_char_with_raw(rt, out_ch, raw_ascii.to_string());
                return true;
            }
            return self.is_composing();
        }
        // Caps Lock ON + Letter in Chinese mode -> direct/inline uppercase ASCII
        if !ctrl && !alt && caps_lock && ch.is_ascii_alphabetic() {
            self.finalize_or_clear_pending_bpmf(rt);
            let out_ch = Self::resolve_direct_alpha_case(
                ch,
                shift,
                caps_lock,
                cfg.shift_key_always_commit_uppercase,
            );
            let raw_ascii = if shift ^ caps_lock {
                ch.to_ascii_uppercase()
            } else {
                ch.to_ascii_lowercase()
            };
            self.insert_or_commit_passthrough_char_with_raw(rt, out_ch, raw_ascii.to_string());
            return true;
        }

        // 5. Normal unshifted Bopomofo key
        if !ctrl && !alt && self.bpmf.is_valid_key(ch) {
            self.bpmf.combine_key(ch);
            if self.bpmf.has_tone_marker() {
                return self.commit_current_smart_syllable(rt);
            }
            self.state_changed = true;
            return true;
        }

        // 6. Unshifted non-Bopomofo punctuation (e.g. `[`, `]`, `'`, `=`, etc.)
        if !ctrl && !alt {
            if let Some(punct_q) = self.resolve_smart_punctuation_key(rt, cfg.layout, ch, false, false)
            {
                if !self.bpmf.is_empty() {
                    let _ = self.commit_current_smart_syllable(rt);
                }
                let fb = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .first()
                    .map(|h| h.value.to_string())
                    .unwrap_or_else(|| ch.to_string());
                let ov = self.smart.insert_slot_with_raw(
                    punct_q,
                    fb,
                    ch.to_string(),
                    &rt.lexicon,
                    &rt.user_cache,
                );
                if !ov.is_empty() {
                    self.finalize_commit(rt, &ov);
                }
                self.state_changed = true;
                return true;
            }
            // Pass unshifted non-Bopomofo digits/symbols (e.g. digits in Hsu / Pinyin) through when idle
            // (`RPCService.cpp:584-595`), or inline when composing.
            if self.bpmf.is_empty() {
                if self.smart.is_empty() {
                    return false;
                }
                self.insert_or_commit_passthrough_char(rt, ch);
                return true;
            }
        }

        self.is_composing()
    }

    fn update_mark_mode_tooltip(&mut self, locale: &str) {
        let ui_loc = UiLocale::from_tag(locale);
        if let Some((_, phrase)) = self.smart.marked_phrase_and_qstring() {
            self.tooltip = match ui_loc {
                UiLocale::ZhHk => format!("正在選取字詞組：「{phrase}」，請按 Enter 加入詞庫"),
                UiLocale::ZhCn => format!("正在选取字词组：“{phrase}”，请按 Enter 加入词库"),
                UiLocale::En => format!("Selected phrase \"{phrase}\" — press Enter to save"),
            };
        } else if let Some((_, text)) = self.smart.marked_preview_text() {
            self.tooltip = match ui_loc {
                UiLocale::ZhHk => format!("選取範圍：「{text}」（需 2～6 個中文字才可加入詞庫）"),
                UiLocale::ZhCn => format!("选取范围：“{text}”（需 2～6 个中文字才可加入词库）"),
                UiLocale::En => format!("Selection \"{text}\" (select 2–6 Chinese characters to save)"),
            };
        }
    }

    fn finalize_or_clear_pending_bpmf(&mut self, rt: &mut EngineRuntime) {
        if self.bpmf.is_empty() {
            return;
        }
        let q = self.bpmf.absolute_order_query_string();
        if rt.lexicon.has_unigrams(&q) || rt.user_cache.unigrams.contains_key(&q) {
            let _ = self.commit_current_smart_syllable(rt);
        } else {
            self.bpmf.clear();
        }
    }

    fn insert_or_commit_passthrough_char(&mut self, rt: &mut EngineRuntime, ch: char) {
        self.insert_or_commit_passthrough_char_with_raw(rt, ch, ch.to_string());
    }

    fn insert_or_commit_passthrough_char_with_raw(
        &mut self,
        rt: &mut EngineRuntime,
        ch: char,
        raw_ascii: String,
    ) {
        if self.smart.is_empty() {
            self.finalize_commit(rt, &ch.to_string());
        } else {
            let ov = self.smart.insert_passthrough_char_with_raw(
                ch,
                raw_ascii,
                &rt.lexicon,
                &rt.user_cache,
            );
            if !ov.is_empty() {
                self.finalize_commit(rt, &ov);
            }
            self.state_changed = true;
        }
    }

    fn commit_current_smart_syllable(&mut self, rt: &mut EngineRuntime) -> bool {
        let q = self.bpmf.absolute_order_query_string();
        let fallback = self.bpmf.composed_string();
        let raw_keys = self.bpmf.take_raw_keys();

        if rt.lexicon.has_unigrams(&q) || rt.user_cache.unigrams.contains_key(&q) {
            self.bpmf.clear();
            let overflow = self.smart.insert_slot_with_raw(
                q,
                fallback,
                raw_keys,
                &rt.lexicon,
                &rt.user_cache,
            );
            if !overflow.is_empty() {
                self.finalize_commit(rt, &overflow);
            }
            self.state_changed = true;
            return true;
        }

        // BopomofoCorrection (`bopomofo-correction.cin`): Zhuyinwen shorthand correction
        // maps standalone Bopomofo keys (e.g. `ㄅ` -> `不`, `吧`, ...) directly to Chinese words.
        if rt.is_around_filter_activated(BOPOMOFO_CORRECTION_FILTER_ID) {
            if let Some(corr) = rt
                .lexicon
                .system_cin("BopomofoCorrection-bopomofo-correction-cin")
            {
                let hits = corr.lookup_exact(&fallback);
                if !hits.is_empty() {
                    self.bpmf.clear();
                    if self.smart.is_empty() {
                        if hits.len() == 1 {
                            self.finalize_commit(rt, &hits[0]);
                        } else {
                            let cfg = rt.smart_mandarin_config();
                            self.candidates = CandidateState::Traditional(hits);
                            self.trad_cand_raw_keys = raw_keys;
                            self.cand_sel_keys = cfg.selection_keys;
                            self.cand_page = 0;
                            self.cand_highlight = 0;
                            self.state_changed = true;
                        }
                    } else {
                        let overflow = self.smart.insert_slot_with_raw(
                            format!("_punctuation_zhuyin_{fallback}"),
                            hits[0].clone(),
                            raw_keys,
                            &rt.lexicon,
                            &rt.user_cache,
                        );
                        if !overflow.is_empty() {
                            self.finalize_commit(rt, &overflow);
                        }
                        self.state_changed = true;
                    }
                    return true;
                }
            }
        }

        self.bpmf.clear();
        self.beep = true;
        self.state_changed = true;
        true
    }

    fn resolve_smart_punctuation_key(
        &self,
        rt: &EngineRuntime,
        layout: KeyboardLayout,
        ch: char,
        ctrl: bool,
        alt: bool,
    ) -> Option<String> {
        let candidates = if ctrl && alt {
            vec![format!("_ctrl_opt_{ch}"), format!("_ctrl_opt_{}", ch.to_ascii_lowercase())]
        } else if ctrl {
            vec![format!("_ctrl_{ch}"), format!("_ctrl_{}", ch.to_ascii_lowercase())]
        } else {
            vec![
                format!("_punctuation_{}_{ch}", layout.name()),
                format!("_punctuation_{ch}"),
            ]
        };
        for key in candidates {
            if rt.lexicon.has_unigrams(&key) {
                return Some(key);
            }
        }
        None
    }

    fn handle_traditional_mandarin_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.traditional_mandarin_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        // Ctrl+0 / Ctrl+1: open `_punctuation_list` when reading is empty (`OVIMTraditionalMandarin.cpp:175-177`),
        // or beep and keep reading when composing (`OVIMTraditionalMandarin.cpp:191-197`).
        if ctrl && !alt && matches!(key_code, 48 | 49) {
            if !self.bpmf.is_empty() {
                self.beep = true;
                return true;
            }
            let mut items: Vec<String> = rt
                .lexicon
                .find_unigrams("_punctuation_list")
                .into_iter()
                .map(|h| h.value.to_string())
                .collect();
            if items.is_empty() {
                items = rt.lexicon.find_bpmf_chars("_punctuation_list");
            }
            if items.len() == 1 {
                self.finalize_commit(rt, &items[0]);
                return true;
            } else if !items.is_empty() {
                self.candidates = CandidateState::Traditional(items);
                self.cand_sel_keys = cfg.selection_keys;
                self.cand_page = 0;
                self.cand_highlight = 0;
                self.state_changed = true;
                return true;
            }
            return false;
        }

        match key_code {
            KEY_BACKSPACE => {
                if !self.bpmf.is_empty() {
                    self.bpmf.backspace();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_ESC => {
                if !self.bpmf.is_empty() {
                    self.bpmf.clear();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_SPACE => {
                if !self.bpmf.is_empty() {
                    return self.finalize_traditional_syllable(rt, &cfg, true);
                }
                return false;
            }
            KEY_RETURN => {
                if !self.bpmf.is_empty() {
                    self.bpmf.clear();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            _ => {}
        }

        if !(33..=126).contains(&key_code) {
            return !self.bpmf.is_empty();
        }
        let ch = key_code as u8 as char;

        // Physical Numpad (`MOD_NUMLOCK`): pass through when idle (`RPCService.cpp:537-548, 584-595`,
        // `OVIMTraditionalMandarin.cpp:184-188`); discard buffered Bopomofo without beeping and
        // commit the numpad character when composing (`OVIMTraditionalMandarin.cpp:271, 286-293`).
        if numlock && !ctrl && !alt {
            if self.bpmf.is_empty() {
                return false;
            }
            self.bpmf.clear();
            self.finalize_commit(rt, &ch.to_string());
            return true;
        }

        if shift || ctrl {
            if let Some(punct_q) = self.resolve_smart_punctuation_key(rt, cfg.layout, ch, ctrl, alt)
            {
                self.bpmf.clear();
                let mut items: Vec<String> = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .into_iter()
                    .map(|h| h.value.to_string())
                    .collect();
                if items.is_empty() {
                    items = rt.lexicon.find_bpmf_chars(&punct_q);
                }
                if items.len() == 1 {
                    self.finalize_commit(rt, &items[0]);
                    return true;
                } else if !items.is_empty() {
                    self.candidates = CandidateState::Traditional(items);
                    self.trad_cand_raw_keys = if !ctrl && !alt {
                        ch.to_string()
                    } else {
                        String::new()
                    };
                    self.cand_sel_keys = cfg.selection_keys;
                    self.cand_page = 0;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
            }
            if shift && !ctrl && !alt && ch.is_ascii_alphabetic() {
                self.bpmf.clear();
                let out_ch = Self::resolve_direct_alpha_case(ch, shift, caps_lock, false);
                self.finalize_commit(rt, &out_ch.to_string());
                return true;
            }
            return !self.bpmf.is_empty();
        }
        if !ctrl && !alt && caps_lock && ch.is_ascii_alphabetic() {
            self.bpmf.clear();
            let out_ch = Self::resolve_direct_alpha_case(ch, shift, caps_lock, false);
            self.finalize_commit(rt, &out_ch.to_string());
            return true;
        }

        if !ctrl && !alt && self.bpmf.is_valid_key(ch) {
            self.bpmf.combine_key(ch);
            if self.bpmf.has_tone_marker() {
                return self.finalize_traditional_syllable(rt, &cfg, false);
            }
            self.state_changed = true;
            return true;
        }

        // Unshifted layout-specific punctuation when idle
        if !ctrl && !alt && !shift && self.bpmf.is_empty() {
            if let Some(punct_q) = self.resolve_smart_punctuation_key(rt, cfg.layout, ch, false, false)
            {
                let mut items: Vec<String> = rt
                    .lexicon
                    .find_unigrams(&punct_q)
                    .into_iter()
                    .map(|h| h.value.to_string())
                    .collect();
                if items.is_empty() {
                    items = rt.lexicon.find_bpmf_chars(&punct_q);
                }
                if items.len() == 1 {
                    self.finalize_commit(rt, &items[0]);
                    return true;
                } else if !items.is_empty() {
                    self.candidates = CandidateState::Traditional(items);
                    self.trad_cand_raw_keys = ch.to_string();
                    self.cand_sel_keys = cfg.selection_keys;
                    self.cand_page = 0;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
            }
        }

        if !self.bpmf.is_empty() {
            self.beep = true;
            return true;
        }
        false
    }

    fn finalize_traditional_syllable(
        &mut self,
        rt: &EngineRuntime,
        cfg: &TraditionalMandarinConfig,
        tone1_space: bool,
    ) -> bool {
        let abs = self.bpmf.absolute_order_query_string();
        let mut items = rt.lexicon.find_bpmf_chars(&abs);
        if items.is_empty() {
            items = rt
                .lexicon
                .find_unigrams(&abs)
                .into_iter()
                .map(|h| h.value.to_string())
                .collect();
        }
        if !cfg.use_encoding.is_empty() {
            items.retain(|c| EngineRuntime::matches_encoding_filter(&cfg.use_encoding, c));
        }
        if items.is_empty() {
            self.bpmf.clear();
            self.beep = true;
            self.state_changed = true;
            return true;
        }
        if items.len() == 1 {
            self.bpmf.clear();
            self.finalize_commit(rt, &items[0]);
            return true;
        }
        self.candidates = CandidateState::Traditional(items);
        self.trad_cand_raw_keys = if tone1_space {
            format!("{} ", self.bpmf.raw_keys())
        } else {
            self.bpmf.raw_keys().to_string()
        };
        self.cand_sel_keys = cfg.selection_keys.clone();
        self.cand_page = 0;
        self.cand_highlight = 0;
        self.state_changed = true;
        true
    }

    fn generic_selection_keys(cin: &CinTable, cfg: &GenericImConfig) -> Vec<char> {
        let mut keys: Vec<char> = if cin.selkey.is_empty() {
            "1234567890".chars().collect()
        } else {
            cin.selkey.chars().collect()
        };
        if cfg.use_space_as_first_candidate {
            if !keys.contains(&' ') {
                keys.insert(0, ' ');
                if keys.len() > 10 {
                    keys.truncate(10);
                }
            }
        } else {
            keys.retain(|c| *c != ' ' && *c != '\t');
            if keys.is_empty() {
                keys = "1234567890".chars().collect();
            }
        }
        keys
    }

    fn compose_generic(
        &mut self,
        rt: &mut EngineRuntime,
        module_id: &str,
        cin: &CinTable,
        cfg: &GenericImConfig,
        send_if_single: bool,
        live_compose: bool,
    ) {
        let pat: String = self.generic_keys.iter().collect();
        if pat.is_empty() {
            self.close_candidates();
            return;
        }
        let limit = if live_compose { 128 } else { 256 };
        let live_prefix_fallback = live_compose && !send_if_single && cfg.compose_while_typing;
        let (mut cands, is_wildcard) = rt.lookup_generic_candidates_inner(
            module_id,
            cin,
            cfg,
            &pat,
            limit,
            false,
            live_prefix_fallback,
        );
        let mut annotations: Vec<String> = Vec::new();
        let primary_empty = cands.is_empty();
        let min_en_len = if primary_empty { 2 } else { 3 };
        if rt.is_english_translation_enabled()
            && !is_wildcard
            && pat.len() >= min_en_len
            && pat.bytes().all(|b| b.is_ascii_lowercase())
        {
            let en_hits = rt.lookup_english_translation_candidates(&pat, primary_empty, 24);
            if !en_hits.is_empty() {
                let mut seen: HashSet<String> = cands.iter().cloned().collect();
                annotations = vec![String::new(); cands.len()];
                for (text, key_en) in en_hits {
                    if EngineRuntime::matches_encoding_filter(&cfg.use_encoding, &text)
                        && seen.insert(text.clone())
                    {
                        cands.push(text);
                        annotations.push(format!("{key_en} · 英譯"));
                    }
                }
                if primary_empty && seen.insert(pat.clone()) {
                    cands.push(pat.clone());
                    annotations.push("EN".to_string());
                }
                if annotations.iter().all(|a| a.is_empty()) {
                    annotations.clear();
                }
            }
        }
        if cands.is_empty() {
            if send_if_single {
                self.beep = true;
                if cfg.clear_reading_on_error {
                    self.clear_generic_keys();
                }
            }
            self.close_candidates();
            self.state_changed = true;
            return;
        }
        if cands.len() == 1 && send_if_single {
            self.clear_generic_keys();
            self.close_candidates();
            self.finalize_commit(rt, &cands[0]);
            return;
        }
        let query_key = EngineRuntime::normalize_generic_query_key(
            module_id,
            cin,
            &pat,
            cfg.match_zero_or_more_char,
            cfg.use_uiojkl_stroke_keys,
        );
        self.candidates = CandidateState::Generic {
            items: cands,
            annotations,
            live_compose,
            module_id: module_id.to_string(),
            query_key,
            is_wildcard,
        };
        self.cand_sel_keys = Self::generic_selection_keys(cin, cfg);
        self.cand_page = 0;
        self.cand_highlight = 0;
        self.state_changed = true;
    }

    fn compose_generic_english_only(&mut self, rt: &EngineRuntime) {
        let pat: String = self.generic_keys.iter().collect();
        if pat.is_empty() {
            self.close_candidates();
            return;
        }
        let use_encoding = rt.active_im_use_encoding(&self.active_im);
        let en_hits = rt.lookup_english_translation_candidates(&pat, true, 36);
        let mut items: Vec<String> = Vec::with_capacity(en_hits.len() + 1);
        let mut annotations: Vec<String> = Vec::with_capacity(en_hits.len() + 1);
        let mut seen: HashSet<String> = HashSet::new();
        for (text, key_en) in en_hits {
            if EngineRuntime::matches_encoding_filter(&use_encoding, &text)
                && seen.insert(text.clone())
            {
                items.push(text);
                annotations.push(format!("{key_en} · 英譯"));
            }
        }
        if pat.len() >= 2 && seen.insert(pat.clone()) {
            items.push(pat.clone());
            annotations.push("EN".to_string());
        }
        if items.is_empty() {
            self.close_candidates();
            return;
        }
        self.candidates = CandidateState::Generic {
            items,
            annotations,
            live_compose: true,
            module_id: self.active_im.clone(),
            query_key: pat,
            is_wildcard: false,
        };
        self.cand_sel_keys = "123456789".chars().collect();
        self.cand_page = 0;
        self.cand_highlight = 0;
        self.state_changed = true;
    }

    fn refresh_english_fallback_candidates(&mut self, rt: &EngineRuntime) {
        let pat = self.english_fallback_keys.clone();
        if pat.is_empty() {
            self.close_candidates();
            return;
        }
        let use_encoding = rt.active_im_use_encoding(&self.active_im);
        let en_hits = rt.lookup_english_translation_candidates(&pat, true, 36);
        let mut items: Vec<BlendedCandidate> = Vec::with_capacity(en_hits.len() + 1);
        let mut seen: HashSet<String> = HashSet::new();
        for (text, key_en) in en_hits {
            if EngineRuntime::matches_encoding_filter(&use_encoding, &text)
                && seen.insert(text.clone())
            {
                items.push(BlendedCandidate {
                    text,
                    annotation: format!("{key_en} · 英譯"),
                    dynamic_key: None,
                });
            }
        }
        if seen.insert(pat.clone()) {
            items.push(BlendedCandidate {
                text: pat.clone(),
                annotation: "EN".to_string(),
                dynamic_key: None,
            });
        }
        self.candidates = CandidateState::Blended {
            items,
            query_key: pat,
            live_compose: true,
        };
        self.cand_sel_keys = "123456789".chars().collect();
        self.cand_page = 0;
        self.cand_highlight = 0;
    }

    fn handle_english_fallback_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        if ctrl || alt {
            self.beep = true;
            self.state_changed = true;
            return true;
        }
        match key_code {
            KEY_BACKSPACE => {
                self.english_fallback_keys.pop();
                if self.english_fallback_keys.is_empty() {
                    self.close_candidates();
                } else {
                    self.refresh_english_fallback_candidates(rt);
                }
                self.state_changed = true;
                return true;
            }
            KEY_ESC => {
                self.english_fallback_keys.clear();
                self.close_candidates();
                self.state_changed = true;
                return true;
            }
            KEY_RETURN => {
                let raw = std::mem::take(&mut self.english_fallback_keys);
                self.close_candidates();
                self.finalize_commit(rt, &raw);
                return true;
            }
            KEY_SPACE => {
                if self.candidates.is_visible() {
                    let global = self.cand_page * self.per_page() + self.cand_highlight;
                    return self.apply_candidate_index(rt, global);
                }
                let raw = std::mem::take(&mut self.english_fallback_keys);
                self.finalize_commit(rt, &raw);
                return true;
            }
            _ => {}
        }
        if !(33..=126).contains(&key_code) {
            return true;
        }
        let ch = key_code as u8 as char;
        if !numlock && (shift || caps_lock) && ch.is_ascii_alphabetic() {
            let raw = std::mem::take(&mut self.english_fallback_keys);
            self.close_candidates();
            let shift_always_upper = rt.active_im_shift_always_upper(&self.active_im);
            let out_ch =
                Self::resolve_direct_alpha_case(ch, shift, caps_lock, shift_always_upper);
            self.finalize_commit(rt, &format!("{raw}{out_ch}"));
            return true;
        }
        if !numlock && !shift && !caps_lock && ch.is_ascii_lowercase() {
            if self.english_fallback_keys.len() < BLENDED_MAX_KEY_LEN {
                self.english_fallback_keys.push(ch);
                self.refresh_english_fallback_candidates(rt);
                self.state_changed = true;
            } else {
                self.beep = true;
                self.state_changed = true;
            }
            return true;
        }
        self.beep = true;
        self.state_changed = true;
        true
    }

    fn refresh_blended_mixed_candidates(&mut self, rt: &EngineRuntime) {
        let pat: String = self.generic_keys.iter().collect();
        if pat.is_empty() {
            self.close_candidates();
            return;
        }
        let bcfg = rt.blended_mixed_config();
        if self.blended_is_ascii_token_mode() {
            let raw_pat: String = self.generic_raw_keys.iter().collect();
            self.candidates = CandidateState::Blended {
                items: vec![BlendedCandidate {
                    text: raw_pat.clone(),
                    annotation: "EN".to_string(),
                    dynamic_key: None,
                }],
                query_key: raw_pat,
                live_compose: true,
            };
            self.cand_sel_keys = bcfg.selection_keys;
            self.cand_page = 0;
            self.cand_highlight = 0;
            return;
        }

        let pri_mod_id = bcfg.cangjie_module_id();
        let sec_mod_id = bcfg.secondary_cangjie_module_id();
        let pri_cin = rt.lookup_cin_table(pri_mod_id);
        let sec_cin = rt.lookup_cin_table(sec_mod_id);
        let mut pri_cfg = rt.generic_im_config(pri_mod_id);
        pri_cfg.use_encoding = bcfg.use_encoding.clone();
        pri_cfg.use_dynamic_frequency = bcfg.use_dynamic_frequency;
        let mut sec_cfg = rt.generic_im_config(sec_mod_id);
        sec_cfg.use_encoding = bcfg.use_encoding.clone();
        sec_cfg.use_dynamic_frequency = bcfg.use_dynamic_frequency;

        let has_wc = pat.contains('?') || pat.contains('*');
        let is_zx_punct = pat.starts_with("zx");
        let is_non_zx_z = pat.starts_with('z') && !is_zx_punct;
        let mut items: Vec<BlendedCandidate> = Vec::new();
        let mut text_to_idx: std::collections::HashMap<String, usize> =
            std::collections::HashMap::new();
        let mut cj_exact_count = 0usize;
        let mut cj_prefix_tail_start: Option<usize> = None;

        // 1. Unified Cangjie layer (`倉`): preferred CJ3/CJ5 exact match locked at #1,
        //    sibling-generation exact matches immediately behind with per-table `dynamic_key`,
        //    dual-table `3..4`-key prefix completions with dynamic remaining-radical hints (`+金`),
        //    and `zx*`-only z-prefix punctuation (never blocking Cantonese/English).
        if has_wc {
            for (mod_id, cin_opt, cfg_ref) in [
                (pri_mod_id, &pri_cin, &pri_cfg),
                (sec_mod_id, &sec_cin, &sec_cfg),
            ] {
                if let Some(ref cin) = cin_opt {
                    let (cj_cands, _) =
                        rt.lookup_generic_candidates(mod_id, cin, cfg_ref, &pat, 128, false);
                    for c in cj_cands {
                        if !text_to_idx.contains_key(&c) {
                            text_to_idx.insert(c.clone(), items.len());
                            items.push(BlendedCandidate {
                                text: c,
                                annotation: format!("{pat} · 倉"),
                                dynamic_key: None,
                            });
                        }
                    }
                }
            }
            if !items.is_empty() {
                self.candidates = CandidateState::Blended {
                    items,
                    query_key: pat,
                    live_compose: true,
                };
                self.cand_sel_keys = bcfg.selection_keys;
                self.cand_page = 0;
                self.cand_highlight = 0;
                return;
            }
            self.close_candidates();
            return;
        } else if is_zx_punct {
            for (mod_id, cin_opt, cfg_ref) in [
                (pri_mod_id, &pri_cin, &pri_cfg),
                (sec_mod_id, &sec_cin, &sec_cfg),
            ] {
                if let Some(ref cin) = cin_opt {
                    let (cj_cands, _) =
                        rt.lookup_generic_candidates(mod_id, cin, cfg_ref, &pat, 64, false);
                    for c in cj_cands {
                        if !text_to_idx.contains_key(&c) {
                            text_to_idx.insert(c.clone(), items.len());
                            items.push(BlendedCandidate {
                                text: c,
                                annotation: format!("{pat} · 倉"),
                                dynamic_key: Some((mod_id.to_string(), pat.clone())),
                            });
                        }
                    }
                }
            }
        } else if !is_non_zx_z {
            for (mod_id, cin_opt, cfg_ref) in [
                (pri_mod_id, &pri_cin, &pri_cfg),
                (sec_mod_id, &sec_cin, &sec_cfg),
            ] {
                if let Some(ref cin) = cin_opt {
                    let (cj_exact, _) =
                        rt.lookup_generic_candidates(mod_id, cin, cfg_ref, &pat, 64, false);
                    for c in cj_exact {
                        cj_exact_count += 1;
                        if !text_to_idx.contains_key(&c) {
                            text_to_idx.insert(c.clone(), items.len());
                            items.push(BlendedCandidate {
                                text: c,
                                annotation: format!("{pat} · 倉"),
                                dynamic_key: Some((mod_id.to_string(), pat.clone())),
                            });
                        }
                    }
                }
            }
            // Layer 1b: Dual-code Cangjie prefix completion with dynamic remaining-radical hint
            // when no exact Cangjie code matches yet (e.g., `grmb` -> `頡 (grmbc (+金) · 倉)`,
            // `dllm` -> `蠶 (dllmi (+戈) · 倉)`), capped at 6 results.
            if cj_exact_count == 0 && pat.len() >= 3 && pat.len() <= 4 {
                Self::collect_blended_cangjie_prefix_hits(
                    &pat,
                    &bcfg.use_encoding,
                    &pri_cin,
                    &sec_cin,
                    6,
                    &mut text_to_idx,
                    &mut items,
                );
            }
        }

        // 2. Cantonese layer (`粵`): active SmartCantonese scheme single-syllables + `@CI:` phrase acronyms.
        if pat.bytes().all(|b| b.is_ascii_lowercase()) {
            let canto_cfg = rt.smart_cantonese_config();
            let canto_scheme = canto_cfg.scheme;
            let mut canto_scored: Vec<(f32, String, String)> = Vec::new();
            // 2a. Single-syllable readings in active scheme (NewYale default / Yale / SidneyLau / EduHK / Jyutping).
            if pat.len() <= 8 {
                let parsed = cantonese::parse_cantonese_syllable(canto_scheme, &pat);
                let mut seen_jp: HashSet<String> = HashSet::new();
                for syl in parsed {
                    if !seen_jp.insert(syl.jyutping_base.clone()) {
                        continue;
                    }
                    let q = format!("{}{}", cantonese::CANTONESE_KEY_PREFIX, syl.jyutping_base);
                    for hit in rt.lexicon.find_unigrams(&q).into_iter().take(16) {
                        if EngineRuntime::matches_encoding_filter(&bcfg.use_encoding, hit.value) {
                            canto_scored.push((
                                hit.log_prob,
                                hit.value.to_string(),
                                format!("{pat} · 粵"),
                            ));
                        }
                    }
                }
            }
            // 2b. `@CI:` Cantonese phrase initial acronyms via canonical SSOT onset encoder
            // (`tlw` -> `銅鑼灣`, `szl` -> `寫字樓`, `djs` -> `大嶼山`, `jlc` -> `遊樂場`).
            if pat.len() >= 2 && pat.len() <= 10 {
                for (word, sc) in cantonese::lookup_cantonese_acronym_phrases(
                    canto_scheme,
                    canto_cfg.fuzzy_lazy_sounds,
                    &rt.lexicon,
                    &pat,
                    24,
                ) {
                    if EngineRuntime::matches_encoding_filter(&bcfg.use_encoding, &word) {
                        canto_scored.push((sc + 0.35, word, format!("{pat} · 粵")));
                    }
                }
                if pat.len() >= 3 {
                    let ci_exact = format!("{}{pat}", cantonese::CANTONESE_ANCHOR_PREFIX);
                    let ci_prefs = rt.lexicon.find_unigrams_by_prefix(&ci_exact, 12);
                    for (qstr, hits) in ci_prefs {
                        if qstr == ci_exact {
                            continue;
                        }
                        let ci_code = qstr
                            .strip_prefix(cantonese::CANTONESE_ANCHOR_PREFIX)
                            .unwrap_or(qstr);
                        if let Some(top) = hits.first() {
                            let word = top
                                .value
                                .split_once('\t')
                                .map(|(w, _)| w)
                                .unwrap_or(top.value);
                            if !word.is_empty()
                                && EngineRuntime::matches_encoding_filter(&bcfg.use_encoding, word)
                            {
                                canto_scored.push((
                                    top.log_prob - 0.50,
                                    word.to_string(),
                                    format!("{ci_code} · 粵"),
                                ));
                            }
                        }
                    }
                }
            }
            canto_scored.sort_by(|a, b| {
                b.0.partial_cmp(&a.0)
                    .unwrap_or(std::cmp::Ordering::Equal)
                    .then_with(|| a.1.cmp(&b.1))
            });

            // 3. Clean-room `@E:` English -> Cantonese/Traditional layer (`英譯`).
            let en_hits: Vec<(String, String)> = rt
                .lookup_english_translation_candidates(&pat, pat.len() >= 2, 36)
                .into_iter()
                .filter(|(text, _)| EngineRuntime::matches_encoding_filter(&bcfg.use_encoding, text))
                .collect();
            let en_exact_present = en_hits.iter().any(|(_, k)| k == &pat);

            // When English is an exact match (e.g. `but`, `sometimes`, `use`, `forget`, `remember`,
            // `english`, `help`, `sound`), surface exact `英譯` ahead of Cantonese so English lookup
            // lands on Page 1 immediately (exact Cangjie `#1` still remains strictly first!).
            if en_exact_present {
                for (text, key_en) in &en_hits {
                    if key_en != &pat {
                        continue;
                    }
                    if let Some(&idx) = text_to_idx.get(text) {
                        if items[idx].annotation.ends_with(" · 粵") {
                            items[idx].annotation = format!("{key_en} · 英譯·粵");
                        }
                    } else {
                        text_to_idx.insert(text.clone(), items.len());
                        items.push(BlendedCandidate {
                            text: text.clone(),
                            annotation: format!("{key_en} · 英譯"),
                            dynamic_key: None,
                        });
                    }
                }
            }

            let mut canto_added = 0usize;
            for (_, text, ann) in canto_scored {
                if canto_added >= 36 {
                    break;
                }
                if let Some(&idx) = text_to_idx.get(&text) {
                    if items[idx].annotation.ends_with(" · 英譯") {
                        items[idx].annotation = format!("{pat} · 英譯·粵");
                    }
                    continue;
                }
                text_to_idx.insert(text.clone(), items.len());
                items.push(BlendedCandidate {
                    text,
                    annotation: ann,
                    dynamic_key: None,
                });
                canto_added += 1;
            }

            for (text, key_en) in en_hits {
                if let Some(&idx) = text_to_idx.get(&text) {
                    if items[idx].annotation.ends_with(" · 粵") {
                        items[idx].annotation = format!("{key_en} · 英譯·粵");
                    }
                    continue;
                }
                text_to_idx.insert(text.clone(), items.len());
                items.push(BlendedCandidate {
                    text,
                    annotation: format!("{key_en} · 英譯"),
                    dynamic_key: None,
                });
            }

            // 3.5. Post-Cantonese/English dual-code Cangjie `3..4`-key prefix completion tail
            //      when an exact Cangjie character already exists (e.g., `rrr` -> `#1 品`, followed
            //      by `喿 (+木)`, `噪 (+木)`, `𠻝 (+竹)`, `嘽 (+十)`, `碞 (+口)`, `㗊 (+口)`,
            //      `㗁 (+尸)`, `喦 (+山)`, `嵒 (+山)`), capped at 12 and strictly placed AFTER
            //      Cantonese (`粵`) / English (`英譯`) so `#1` exact CJ and `#2+` Cantonese/English
            //      (e.g., `tlw -> 苖, 銅鑼灣`) are never displaced.
            if !has_wc
                && !is_zx_punct
                && !is_non_zx_z
                && cj_exact_count > 0
                && pat.len() >= 3
                && pat.len() <= 4
            {
                cj_prefix_tail_start = Some(items.len());
                Self::collect_blended_cangjie_prefix_hits(
                    &pat,
                    &bcfg.use_encoding,
                    &pri_cin,
                    &sec_cin,
                    12,
                    &mut text_to_idx,
                    &mut items,
                );
            }

            // 4. Literal English candidate (`EN`) for true 中英混打.
            if pat.len() >= 2 && !text_to_idx.contains_key(&pat) {
                items.push(BlendedCandidate {
                    text: pat.clone(),
                    annotation: "EN".to_string(),
                    dynamic_key: None,
                });
            }
        }

        // 5. Context-aware `#2+` bigram boost (never mutates locked Slot #1, Layer 3.5 Cangjie
        //    prefix-completion tail, or trailing `EN`).
        //    Uses unfiltered `adjacent_prev_raw_text` so TC2SC does not break Traditional LM lookups
        //    and intervening passthrough input / clear / activate properly invalidates stale context.
        let en_tail_idx = if items.last().map(|it| it.annotation == "EN").unwrap_or(false) {
            items.len() - 1
        } else {
            items.len()
        };
        let rank_end_idx = cj_prefix_tail_start.unwrap_or(en_tail_idx).min(en_tail_idx);
        if rank_end_idx > 2 && !self.adjacent_prev_raw_text.is_empty() {
            let mut bigram_scores: std::collections::HashMap<String, f32> =
                std::collections::HashMap::new();
            let last_char_owned: Option<String> = if self.adjacent_prev_raw_text.chars().count() > 1 {
                self.adjacent_prev_raw_text.chars().last().map(|c| c.to_string())
            } else {
                None
            };
            let mut lex_map: std::collections::HashMap<&str, f32> =
                std::collections::HashMap::new();
            rt.lexicon
                .collect_bigram_scores_after_prev(&self.adjacent_prev_raw_text, &mut lex_map);
            if let Some(ref lc) = last_char_owned {
                rt.lexicon.collect_bigram_scores_after_prev(lc, &mut lex_map);
            }
            for (k, sc) in lex_map {
                if sc > -9.0 {
                    bigram_scores
                        .entry(k.to_string())
                        .and_modify(|b| {
                            if sc > *b {
                                *b = sc;
                            }
                        })
                        .or_insert(sc);
                }
            }
            for ((prev, _, curr), &sc) in &rt.user_cache.bigrams {
                if sc > -9.0
                    && (prev == &self.adjacent_prev_raw_text
                        || last_char_owned.as_deref() == Some(prev.as_str()))
                {
                    let boosted = sc + 0.25;
                    bigram_scores
                        .entry(curr.clone())
                        .and_modify(|b| {
                            if boosted > *b {
                                *b = boosted;
                            }
                        })
                        .or_insert(boosted);
                }
            }
            if !bigram_scores.is_empty()
                && items[1..rank_end_idx]
                    .iter()
                    .any(|it| bigram_scores.contains_key(&it.text))
            {
                let mut ranked: Vec<(bool, f32, usize, BlendedCandidate)> = items
                    .drain(1..rank_end_idx)
                    .enumerate()
                    .map(|(idx, it)| {
                        let sc = bigram_scores.get(&it.text).copied();
                        (sc.is_some(), sc.unwrap_or(f32::NEG_INFINITY), idx, it)
                    })
                    .collect();
                ranked.sort_by(|a, b| {
                    b.0.cmp(&a.0)
                        .then_with(|| {
                            b.1.partial_cmp(&a.1)
                                .unwrap_or(std::cmp::Ordering::Equal)
                        })
                        .then_with(|| a.2.cmp(&b.2))
                });
                let tail = items.split_off(1);
                items.extend(ranked.into_iter().map(|(_, _, _, it)| it));
                items.extend(tail);
            }
        }

        if items.is_empty() {
            self.close_candidates();
            return;
        }
        self.candidates = CandidateState::Blended {
            items,
            query_key: pat,
            live_compose: true,
        };
        self.cand_sel_keys = bcfg.selection_keys;
        self.cand_page = 0;
        self.cand_highlight = 0;
    }

    /// Single-owner dual-code Cangjie (`3..=4`-key) prefix collector for `BlendedMixed`.
    /// Shared by Layer 1b (`cj_exact_count == 0`, `max_added = 6`) and Layer 3.5
    /// (`cj_exact_count > 0`, `max_added = 12` appended after Cantonese/English and before `EN`).
    fn collect_blended_cangjie_prefix_hits(
        pat: &str,
        use_encoding: &str,
        pri_cin: &Option<Arc<CinTable>>,
        sec_cin: &Option<Arc<CinTable>>,
        max_added: usize,
        text_to_idx: &mut std::collections::HashMap<String, usize>,
        items: &mut Vec<BlendedCandidate>,
    ) {
        let mut pref_hits: Vec<(usize, u8, String, String, String)> = Vec::new();
        for (gen_rank, cin_opt) in [(0u8, pri_cin), (1u8, sec_cin)] {
            let Some(ref cin) = cin_opt else {
                continue;
            };
            let mut seen_len4: HashSet<String> = HashSet::new();
            let mut seen_len5: HashSet<String> = HashSet::new();
            for (k, vals) in cin.entries.range(pat.to_string()..) {
                if !k.starts_with(pat) {
                    break;
                }
                if k.len() <= pat.len()
                    || k.len() > 5
                    || !k.bytes().all(|b| (b'a'..=b'y').contains(&b))
                {
                    continue;
                }
                let is_len4 = k.len() == 4;
                let bucket_full = if is_len4 {
                    seen_len4.len() >= 12
                } else {
                    seen_len5.len() >= 12
                };
                if bucket_full {
                    if pat.len() == 4 || (seen_len4.len() >= 12 && seen_len5.len() >= 12) {
                        break;
                    }
                    continue;
                }
                let rem_rads: String = k[pat.len()..]
                    .chars()
                    .map(|rc| {
                        let s = rc.to_string();
                        cin.keynames.get(&s).cloned().unwrap_or(s)
                    })
                    .collect();
                let bucket = if is_len4 {
                    &mut seen_len4
                } else {
                    &mut seen_len5
                };
                for v in vals {
                    if EngineRuntime::matches_encoding_filter(use_encoding, v)
                        && bucket.insert(v.clone())
                    {
                        pref_hits.push((
                            k.len(),
                            gen_rank,
                            k.clone(),
                            v.clone(),
                            rem_rads.clone(),
                        ));
                        if bucket.len() >= 12 {
                            break;
                        }
                    }
                }
                if (pat.len() == 4 && seen_len5.len() >= 12)
                    || (seen_len4.len() >= 12 && seen_len5.len() >= 12)
                {
                    break;
                }
            }
        }
        pref_hits.sort_by(|a, b| {
            a.0.cmp(&b.0)
                .then_with(|| a.1.cmp(&b.1))
                .then_with(|| a.2.cmp(&b.2))
        });
        let mut pref_added = 0usize;
        for (_, _, k, v, rem_rads) in pref_hits {
            if pref_added >= max_added {
                break;
            }
            if !text_to_idx.contains_key(&v) {
                text_to_idx.insert(v.clone(), items.len());
                let ann = if rem_rads.is_empty() {
                    format!("{k} · 倉")
                } else {
                    format!("{k} (+{rem_rads}) · 倉")
                };
                items.push(BlendedCandidate {
                    text: v,
                    annotation: ann,
                    dynamic_key: None,
                });
                pref_added += 1;
            }
        }
    }

    fn handle_blended_mixed_key(
        &mut self,
        rt: &mut EngineRuntime,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.blended_mixed_config();
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        match key_code {
            KEY_BACKSPACE => {
                if !self.generic_keys.is_empty() {
                    self.pop_generic_key();
                    if self.generic_keys.is_empty() {
                        self.close_candidates();
                    } else {
                        self.refresh_blended_mixed_candidates(rt);
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_ESC => {
                if !self.generic_keys.is_empty() || self.candidates.is_visible() {
                    if cfg.clear_composing_text_with_esc {
                        self.clear_generic_keys();
                        self.close_candidates();
                    } else {
                        self.beep = true;
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_RETURN => {
                if !self.generic_keys.is_empty() {
                    let raw: String = self.generic_raw_keys.iter().collect();
                    self.clear_generic_keys();
                    self.close_candidates();
                    self.finalize_commit(rt, &raw);
                    return true;
                }
                return false;
            }
            KEY_SPACE => {
                if !self.generic_keys.is_empty() {
                    if !self.candidates.is_visible() {
                        self.refresh_blended_mixed_candidates(rt);
                    }
                    if self.candidates.is_visible() {
                        let pc = self.page_count().max(1);
                        if !cfg.use_space_as_first_candidate && pc > 1 {
                            self.lock_generic_live_compose_if_any();
                            self.cand_page = (self.cand_page + 1) % pc;
                            self.cand_highlight = 0;
                            self.state_changed = true;
                            return true;
                        }
                        let global = self.cand_page * self.per_page() + self.cand_highlight;
                        return self.apply_candidate_index(rt, global);
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            _ => {}
        }

        if ctrl || alt {
            if self.generic_keys.is_empty() {
                return false;
            }
            self.beep = true;
            self.state_changed = true;
            return true;
        }
        if !(33..=126).contains(&key_code) {
            return !self.generic_keys.is_empty();
        }
        let physical_ch = key_code as u8 as char;
        let ch = physical_ch;
        if numlock {
            if self.generic_keys.is_empty() {
                return false;
            }
            self.clear_generic_keys();
            self.close_candidates();
            self.finalize_commit(rt, &ch.to_string());
            return true;
        }

        if (shift || caps_lock) && ch.is_ascii_alphabetic() {
            let out_ch = Self::resolve_direct_alpha_case(
                ch,
                shift,
                caps_lock,
                cfg.shift_key_always_commit_uppercase,
            );
            if self.blended_is_ascii_token_mode() {
                if self.generic_keys.len() < BLENDED_TOKEN_MAX_LEN {
                    self.push_generic_key(out_ch, out_ch);
                    self.refresh_blended_mixed_candidates(rt);
                    self.state_changed = true;
                } else {
                    self.beep = true;
                    self.state_changed = true;
                }
                return true;
            }
            if !self.generic_keys.is_empty() {
                let raw: String = self.generic_raw_keys.iter().collect();
                self.clear_generic_keys();
                self.close_candidates();
                self.finalize_commit(rt, &format!("{raw}{out_ch}"));
                return true;
            }
            self.finalize_commit(rt, &out_ch.to_string());
            return true;
        }

        if !caps_lock
            && ((!shift && ch.is_ascii_lowercase())
                || (!self.generic_keys.is_empty()
                    && !self.blended_is_ascii_token_mode()
                    && matches!(ch, '?' | '*')))
        {
            if self.generic_keys.len() < BLENDED_TOKEN_MAX_LEN {
                self.push_generic_key(ch, physical_ch);
                self.refresh_blended_mixed_candidates(rt);
                self.state_changed = true;
            } else {
                self.beep = true;
                self.state_changed = true;
            }
            return true;
        }

        if self.blended_should_extend_ascii_token(ch, shift, caps_lock, numlock) {
            if self.generic_keys.len() < BLENDED_TOKEN_MAX_LEN {
                self.push_generic_key(ch, physical_ch);
                self.refresh_blended_mixed_candidates(rt);
                self.state_changed = true;
            } else {
                self.beep = true;
                self.state_changed = true;
            }
            return true;
        }

        if self.generic_keys.is_empty()
            && self.last_context_was_ascii_digit
            && matches!(ch, '.' | ',' | ':')
        {
            return false;
        }

        let cj_cfg = rt.generic_im_config(cfg.cangjie_module_id());
        if let Some(punct) = Self::generic_punctuation_for_key(rt, &cj_cfg, ch) {
            if self.generic_keys.is_empty() {
                self.finalize_commit(rt, &punct);
                return true;
            }
            let start_len = self.committed.len();
            if self.candidates.is_visible() {
                let global = self.cand_page * self.per_page() + self.cand_highlight;
                let _ = self.apply_candidate_index(rt, global);
            } else {
                let raw: String = self.generic_raw_keys.iter().collect();
                self.clear_generic_keys();
                self.finalize_commit(rt, &raw);
            }
            self.close_candidates();
            self.finalize_commit(rt, &punct);
            if self.committed.len() > start_len {
                self.last_committed = self.committed[start_len..].to_string();
            }
            return true;
        }

        if self.generic_keys.is_empty() {
            return false;
        }
        self.beep = true;
        self.state_changed = true;
        true
    }

    /// Maps Chinese-mode full-width punctuation for Generic `.cin` input methods (HK Cangjie 5,
    /// Quick 5, 5-Stroke, NewYale, Relaxhk, and custom `.cin` tables) for keys NOT claimed by
    /// radicals or `UseOverrideTable`. Keeps `'-'`, `'='`, `'/'`, and `'@'` unmapped in Half-Width
    /// mode so idle dates/paths/emails/equations pass through (`KeyKeyCoreTests` Section 30 and
    /// `KeyKeyTsfTests` Section 20).
    fn generic_chinese_punctuation(ch: char) -> Option<String> {
        let mapped = match ch {
            ',' => Some("，"),
            '.' => Some("。"),
            '?' => Some("？"),
            '!' => Some("！"),
            ':' => Some("："),
            ';' => Some("；"),
            '(' => Some("（"),
            ')' => Some("）"),
            '[' => Some("「"),
            ']' => Some("」"),
            '{' => Some("『"),
            '}' => Some("』"),
            '<' => Some("《"),
            '>' => Some("》"),
            '\'' | '\\' => Some("、"),
            '~' => Some("～"),
            '`' => Some("‘"),
            '"' => Some("“"),
            '#' => Some("＃"),
            '$' => Some("＄"),
            '%' => Some("％"),
            '^' => Some("︿"),
            '&' => Some("＆"),
            '*' => Some("＊"),
            '_' => Some("＿"),
            '+' => Some("＋"),
            '|' => Some("｜"),
            _ => None,
        };
        mapped.map(|s| s.to_string())
    }

    fn generic_punctuation_for_key(
        rt: &EngineRuntime,
        cfg: &GenericImConfig,
        ch: char,
    ) -> Option<String> {
        if !cfg.use_override_table.is_empty() {
            if let Some(ov) = rt.lookup_cin_table(&cfg.use_override_table) {
                if let Some(first) = ov.lookup_exact(&ch.to_string()).first() {
                    return Some(first.clone());
                }
            }
        }
        Self::generic_chinese_punctuation(ch)
    }

    fn handle_generic_cin_key(
        &mut self,
        rt: &mut EngineRuntime,
        module_id: &str,
        key_code: u32,
        ov_modifiers: u32,
    ) -> bool {
        let cfg = rt.generic_im_config(module_id);
        let ctrl = (ov_modifiers & MOD_CTRL) != 0;
        let alt = (ov_modifiers & (MOD_ALT | MOD_OPT)) != 0;
        let shift = (ov_modifiers & MOD_SHIFT) != 0;
        let caps_lock = (ov_modifiers & MOD_CAPSLOCK) != 0;
        let numlock = (ov_modifiers & MOD_NUMLOCK) != 0;

        let Some(cin) = rt.lookup_cin_table(module_id) else {
            return false;
        };

        let is_cj = module_id.eq_ignore_ascii_case("Generic-cj-cin")
            || module_id.eq_ignore_ascii_case("Generic-cj5-hk-cin");
        let is_quick = module_id.eq_ignore_ascii_case("Generic-simplex-cin")
            || module_id.eq_ignore_ascii_case("Generic-simplex5-hk-cin");
        let is_stroke5 = module_id.eq_ignore_ascii_case("Generic-stroke5-cin");
        let has_stroke5_non_stroke_en_key = |keys: &[char]| -> bool {
            is_stroke5
                && rt.is_english_translation_enabled()
                && keys.iter().any(|&k| {
                    k.is_ascii_lowercase()
                        && !cin.is_valid_key_stroke5_aware(
                            k,
                            cfg.match_one_char,
                            cfg.match_zero_or_more_char,
                            cfg.use_uiojkl_stroke_keys,
                        )
                })
        };

        match key_code {
            KEY_BACKSPACE => {
                if !self.generic_keys.is_empty() {
                    let was_live_generic_panel = matches!(
                        &self.candidates,
                        CandidateState::Generic {
                            live_compose: true,
                            ..
                        }
                    );
                    self.pop_generic_key();
                    self.close_candidates();
                    if !self.generic_keys.is_empty() {
                        if has_stroke5_non_stroke_en_key(&self.generic_keys) {
                            self.compose_generic_english_only(rt);
                        } else if cfg.compose_while_typing {
                            self.compose_generic(rt, module_id, &cin, &cfg, false, true);
                        } else if was_live_generic_panel && rt.is_english_translation_enabled() {
                            if is_quick && self.generic_keys.len() == cfg.max_radical_length {
                                self.compose_generic(rt, module_id, &cin, &cfg, false, false);
                                if !self.candidates.is_visible() {
                                    let pat: String = self.generic_keys.iter().collect();
                                    if pat.bytes().all(|b| b.is_ascii_lowercase())
                                        && rt.has_english_translation_prefix(&pat)
                                    {
                                        self.compose_generic_english_only(rt);
                                    }
                                }
                            } else if self.generic_keys.len() >= 2
                                && self.generic_keys.iter().all(|k| k.is_ascii_lowercase())
                            {
                                let pat: String = self.generic_keys.iter().collect();
                                if ((is_quick && self.generic_keys.len() > cfg.max_radical_length)
                                    || !cin.has_key_with_prefix(&pat))
                                    && rt.has_english_translation_prefix(&pat)
                                {
                                    self.compose_generic_english_only(rt);
                                }
                            }
                        }
                    }
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_ESC => {
                if !self.generic_keys.is_empty() {
                    self.clear_generic_keys();
                    self.close_candidates();
                    self.state_changed = true;
                    return true;
                }
                return false;
            }
            KEY_RETURN if shift && !ctrl && !alt => {
                if self.generic_keys.is_empty() {
                    return false;
                }
                let raw: String = self.generic_raw_keys.iter().collect();
                self.clear_generic_keys();
                self.close_candidates();
                self.finalize_commit(rt, &raw);
                return true;
            }
            KEY_SPACE | KEY_RETURN => {
                if self.generic_keys.is_empty() {
                    return false;
                }
                if has_stroke5_non_stroke_en_key(&self.generic_keys) {
                    self.compose_generic_english_only(rt);
                    if !self.candidates.is_visible() {
                        self.beep = true;
                        if cfg.clear_reading_on_error && !cfg.compose_while_typing {
                            self.clear_generic_keys();
                        }
                        self.state_changed = true;
                    }
                    return true;
                }
                self.compose_generic(rt, module_id, &cin, &cfg, true, false);
                return true;
            }
            _ => {}
        }

        // Upstream `OVIMGeneric.cpp:372, 487`: Generic `.cin` tables never bind `_ctrl_*` or `_ctrl_opt_*`
        // punctuation; pass `Ctrl`/`Alt` shortcuts straight through to editors when idle, and beep while
        // preserving buffered radicals when composing.
        if ctrl || alt {
            if self.generic_keys.is_empty() {
                return false;
            }
            self.beep = true;
            self.state_changed = true;
            return true;
        }
        if !(33..=126).contains(&key_code) {
            return !self.generic_keys.is_empty();
        }
        let physical_ch = key_code as u8 as char;
        let mut ch = physical_ch;

        // Physical Numpad (`MOD_NUMLOCK`):
        // - When opt-in G6 one-handed mode (`UseNumpadStrokeKeys`) is active on `Generic-stroke5-cin`:
        //   map `78945` -> `hspnz` and `6` -> `'l'`/`'o'` (`＊` wildcard), `.` -> Backspace, `0/+/*/-//` ->
        //   compose/lock (supporting `ComposeWhileTyping=false` & 0-match recovery), while idle
        //   non-stroke Numpad keys pass through cleanly and composing non-stroke keys beep safely.
        // - Otherwise (default OFF or any other Generic `.cin` module): pass through when idle
        //   (`OVIMGeneric.cpp:372-380`, `RPCService.cpp:537-548, 584-595`); discard buffered radicals
        //   without beeping and commit the numpad character when composing with no candidate panel open
        //   (`OVIMGeneric.cpp:424, 477-485`).
        if numlock && !ctrl && !alt {
            if cfg.use_numpad_stroke_keys && module_id.eq_ignore_ascii_case("Generic-stroke5-cin") {
                if let Some(mapped) = EngineRuntime::map_stroke5_numpad_key(module_id, &cfg, ch) {
                    ch = mapped;
                } else if ch == '.' {
                    if !self.generic_keys.is_empty() {
                        self.pop_generic_key();
                        self.close_candidates();
                        if cfg.compose_while_typing && !self.generic_keys.is_empty() {
                            self.compose_generic(rt, module_id, &cin, &cfg, false, true);
                        }
                        self.state_changed = true;
                        return true;
                    }
                    return false;
                } else if matches!(ch, '0' | '+' | '*' | '-' | '/') {
                    if self.generic_keys.is_empty() {
                        return false;
                    }
                    self.compose_generic(rt, module_id, &cin, &cfg, ch == '0', false);
                    if !self.candidates.is_visible() && self.committed.is_empty() {
                        self.beep = true;
                        self.state_changed = true;
                    }
                    return true;
                } else {
                    if self.generic_keys.is_empty() {
                        return false;
                    }
                    self.beep = true;
                    self.state_changed = true;
                    return true;
                }
            } else {
                if self.generic_keys.is_empty() {
                    return false;
                }
                self.clear_generic_keys();
                self.close_candidates();
                self.finalize_commit(rt, &ch.to_string());
                return true;
            }
        }

        // Shift + Alpha (in case-insensitive tables) or Caps Lock ON + Alpha commits English directly
        // (`OVIMGeneric.cpp:382-415`, respecting per-module `ShiftKeyAlwaysCommitUppercaseCharacters`).
        if !numlock && ((shift && !cin.case_sensitive) || caps_lock) && ch.is_ascii_alphabetic() {
            self.clear_generic_keys();
            self.close_candidates();
            let out_ch = Self::resolve_direct_alpha_case(
                ch,
                shift,
                caps_lock,
                cfg.shift_key_always_commit_uppercase,
            );
            self.finalize_commit(rt, &out_ch.to_string());
            return true;
        }

        // Cangjie/Generic `UseOverrideTable` (e.g. `Punctuations-cj-mixedwidth-cin` / `Punctuations-cj-halfwidth-cin`)
        // runs BEFORE radical lookup when the reading buffer is empty, EXCEPT for structural
        // punctuation radical keys declared/used in multi-key `.cin` tables (e.g., QCode `[]-=`;',./\`,
        // Array30, Dayi) which always compose as radicals (matching `OVIMGeneric.cpp:428`).
        let is_structural_radical =
            cin.is_structural_radical_key(ch, cfg.match_one_char, cfg.match_zero_or_more_char);
        if !numlock
            && !is_structural_radical
            && self.generic_keys.is_empty()
            && !cfg.use_override_table.is_empty()
        {
            if let Some(ov) = rt.lookup_cin_table(&cfg.use_override_table) {
                let ov_items = ov.lookup_exact(&ch.to_string());
                if ov_items.len() == 1 {
                    self.finalize_commit(rt, &ov_items[0]);
                    return true;
                } else if ov_items.len() > 1 {
                    self.candidates = CandidateState::Generic {
                        items: ov_items,
                        annotations: Vec::new(),
                        live_compose: false,
                        module_id: cfg.use_override_table.clone(),
                        query_key: ch.to_string(),
                        is_wildcard: false,
                    };
                    self.cand_sel_keys = Self::generic_selection_keys(&ov, &cfg);
                    self.cand_page = 0;
                    self.cand_highlight = 0;
                    self.state_changed = true;
                    return true;
                }
            }
        }

        let allow_key = numlock || !shift || !ch.is_ascii_alphabetic() || cin.case_sensitive;
        // Guard legacy `.cin` files (such as Relaxhk.cin) that list unused ASCII digits (`1..6`) in
        // `%keyname`/`%endkey` while zero `%chardef` keys actually use those digits:
        //  - When idle, let unused digits pass straight through to the host application.
        //  - When radicals are buffered without a matching digit extension, treat declared `%endkey`
        //    digits as pure commit/compose triggers without pushing the dead digit into `generic_keys`.
        let is_wc_key = Some(ch) == cfg.match_one_char
            || Some(ch) == cfg.match_zero_or_more_char
            || EngineRuntime::is_stroke5_wildcard_alias(
                module_id,
                ch,
                cfg.match_zero_or_more_char,
                cfg.use_uiojkl_stroke_keys,
            );
        let has_buffered_wc = self.generic_keys.iter().any(|&k| {
            Some(k) == cfg.match_one_char
                || Some(k) == cfg.match_zero_or_more_char
                || EngineRuntime::is_stroke5_wildcard_alias(
                    module_id,
                    k,
                    cfg.match_zero_or_more_char,
                    cfg.use_uiojkl_stroke_keys,
                )
        });
        let norm_digit_ch = if cin.case_sensitive {
            ch
        } else {
            ch.to_ascii_lowercase()
        };
        let mut is_unused_digit_key = false;
        if ch.is_ascii_digit() && !is_wc_key && !has_buffered_wc {
            if self.generic_keys.is_empty() {
                let norm_start = norm_digit_ch.to_string();
                if !cin.has_key_with_prefix(&norm_start) {
                    is_unused_digit_key = true;
                }
            } else {
                let mut norm_probe = String::with_capacity(self.generic_keys.len() + 1);
                for &gk in &self.generic_keys {
                    norm_probe.push(gk);
                }
                norm_probe.push(norm_digit_ch);
                if !cin.has_key_with_prefix(&norm_probe) {
                    if cin.is_end_key(ch) {
                        self.compose_generic(rt, module_id, &cin, &cfg, true, false);
                        return true;
                    }
                    is_unused_digit_key = true;
                }
            }
        }
        // When idle (empty radical buffer), `?` configured as single-char wildcard should commit
        // full-width Chinese `？` unless the table explicitly defines `?` as a `%keyname` radical;
        // once at least one radical is buffered (e.g. `a?`), `?` acts as a wildcard normally.
        let is_idle_punct_wildcard = self.generic_keys.is_empty()
            && Some(ch) == cfg.match_one_char
            && !cin.keynames.contains_key(&ch.to_string())
            && !cin.keynames.contains_key(&ch.to_ascii_lowercase().to_string())
            && Self::generic_chinese_punctuation(ch).is_some();
        // When `UseOverrideTable` is active (e.g. half-width or mixed-width punctuation) and radicals
        // are already buffered, non-wildcard punctuation keys owned by the override table must bypass
        // Gen 3 `.cin` punctuation `%keyname` entries (e.g. `,`, `.`) and fall through to auto-commit
        // the buffered radical plus the override punctuation (`a,` -> `日,`).
        let is_override_punct_when_composing = !self.generic_keys.is_empty()
            && !is_wc_key
            && !is_structural_radical
            && !ch.is_ascii_alphanumeric()
            && !cfg.use_override_table.is_empty()
            && rt
                .lookup_cin_table(&cfg.use_override_table)
                .map_or(false, |ov| !ov.lookup_exact(&ch.to_string()).is_empty());
        let in_stroke5_english_only = has_stroke5_non_stroke_en_key(&self.generic_keys);
        if allow_key
            && !is_idle_punct_wildcard
            && !is_override_punct_when_composing
            && !is_unused_digit_key
            && !in_stroke5_english_only
            && cin.is_valid_key_stroke5_aware(
                ch,
                cfg.match_one_char,
                cfg.match_zero_or_more_char,
                cfg.use_uiojkl_stroke_keys,
            )
        {
            let is_wc = is_wc_key;
            if is_quick
                && rt.is_english_translation_enabled()
                && !numlock
                && !shift
                && !caps_lock
                && !is_wc
                && !has_buffered_wc
                && ch.is_ascii_lowercase()
                && self.generic_keys.len() >= cfg.max_radical_length
                && self.generic_keys.len() < BLENDED_MAX_KEY_LEN
                && self.generic_keys.iter().all(|k| k.is_ascii_lowercase())
            {
                let mut extended: String = self.generic_keys.iter().collect();
                extended.push(ch);
                if rt.has_english_translation_prefix(&extended) {
                    self.push_generic_key(ch, physical_ch);
                    self.compose_generic_english_only(rt);
                    self.state_changed = true;
                    return true;
                }
            }
            let max_key_cap = if is_cj && rt.is_english_translation_enabled() && !is_wc && !has_buffered_wc {
                BLENDED_MAX_KEY_LEN
            } else if is_wc || has_buffered_wc {
                cfg.max_radical_length.saturating_add(2)
            } else {
                cfg.max_radical_length
            };
            if self.generic_keys.len() < max_key_cap {
                let stored = if cin.case_sensitive {
                    ch
                } else {
                    ch.to_ascii_lowercase()
                };
                if cfg.compose_while_typing && !is_wc && !has_buffered_wc {
                    let mut next_prefix: String = self.generic_keys.iter().collect();
                    next_prefix.push(stored);
                    let norm_next_prefix = EngineRuntime::normalize_generic_query_key(
                        module_id,
                        &cin,
                        &next_prefix,
                        cfg.match_zero_or_more_char,
                        cfg.use_uiojkl_stroke_keys,
                    );
                    let has_cin_prefix = cin.has_key_with_prefix(&norm_next_prefix);
                    let has_en_prefix = rt.is_english_translation_enabled()
                        && !numlock
                        && !shift
                        && !caps_lock
                        && stored.is_ascii_lowercase()
                        && self.generic_keys.len() < BLENDED_MAX_KEY_LEN
                        && self.generic_keys.iter().all(|k| k.is_ascii_lowercase())
                        && rt.has_english_translation_prefix(&next_prefix);
                    if !has_cin_prefix && !has_en_prefix {
                        // Reject dead non-prefix keys in place (e.g. idle i/q/r/v/z in Relaxhk.cin
                        // or mid-word typo like `chz`) so the buffer never traps 20 silent keys.
                        self.beep = true;
                        self.state_changed = true;
                        return true;
                    }
                }
                let raw_stored = if numlock { physical_ch } else { stored };
                self.push_generic_key(stored, raw_stored);
                self.state_changed = true;
            } else {
                self.beep = true;
                return true;
            }

            let exclude_end_key = self.generic_keys.len() > 1 && is_wc;
            if (cin.is_end_key(ch) && !exclude_end_key)
                || (cfg.should_commit_at_max_radical_length
                    && self.generic_keys.len() >= cfg.max_radical_length
                    && !exclude_end_key)
            {
                self.compose_generic(rt, module_id, &cin, &cfg, true, false);
                return true;
            }

            if cfg.compose_while_typing {
                self.compose_generic(rt, module_id, &cin, &cfg, false, true);
            } else if is_cj
                && rt.is_english_translation_enabled()
                && !is_wc
                && !has_buffered_wc
                && self.generic_keys.len() >= 2
            {
                let pat_now: String = self.generic_keys.iter().collect();
                if !cin.has_key_with_prefix(&pat_now) && rt.has_english_translation_prefix(&pat_now)
                {
                    self.compose_generic(rt, module_id, &cin, &cfg, false, true);
                }
            }
            return true;
        }

        // Global Mode 2 (`EnableEnglishTranslation`) on Stroke5: allow non-stroke lowercase letters
        // to compose English translation lookups cleanly instead of beeping.
        if rt.is_english_translation_enabled()
            && !numlock
            && !shift
            && !caps_lock
            && ch.is_ascii_lowercase()
            && module_id.eq_ignore_ascii_case("Generic-stroke5-cin")
            && self.generic_keys.len() < BLENDED_MAX_KEY_LEN
        {
            self.push_generic_key(ch, physical_ch);
            self.compose_generic_english_only(rt);
            self.state_changed = true;
            return true;
        }

        // Chinese-mode / override-table punctuation fallback (auto-committing buffered radicals first when valid).
        if let Some(punct) = Self::generic_punctuation_for_key(rt, &cfg, ch) {
            if self.generic_keys.is_empty() {
                self.finalize_commit(rt, &punct);
                return true;
            }
            let pat: String = self.generic_keys.iter().collect();
            let (cands, _) = rt.lookup_generic_candidates(module_id, &cin, &cfg, &pat, 4, true);
            if let Some(first_cand) = cands.first() {
                let start_len = self.committed.len();
                self.clear_generic_keys();
                self.close_candidates();
                self.finalize_commit(rt, first_cand);
                self.close_candidates();
                self.finalize_commit(rt, &punct);
                if self.committed.len() > start_len {
                    self.last_committed = self.committed[start_len..].to_string();
                }
                return true;
            }
            self.beep = true;
            if cfg.clear_reading_on_error && !cfg.compose_while_typing {
                self.clear_generic_keys();
            }
            self.state_changed = true;
            return true;
        }

        if self.generic_keys.is_empty() {
            return false;
        }

        self.beep = true;
        true
    }

    /// Captures a step snapshot and immediately consumes transient per-step outputs
    /// (`committed`, `beep`, `state_changed`) so subsequent read-only `snapshot()` /
    /// `kk_session_snapshot` calls never replay an already-delivered commit or beep.
    fn finalize_step_snapshot(&mut self, rt: &EngineRuntime, handled: bool) -> StepSnapshot {
        let snap = self.snapshot(rt, handled);
        self.committed.clear();
        self.beep = false;
        self.state_changed = false;
        snap
    }

    pub fn snapshot(&self, rt: &EngineRuntime, handled: bool) -> StepSnapshot {
        let mut snap = StepSnapshot {
            handled,
            state_changed: self.state_changed || !self.committed.is_empty(),
            beep: self.beep,
            committed_text: self.committed.clone(),
            tool_tip_text: self.tooltip.clone(),
            ..Default::default()
        };

        if self.eval_mode {
            snap.composing_text = format!("={}", self.eval_expr);
            snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
            snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
            snap.solid_highlight_ranges
                .push((0, snap.cursor_index_utf16));
        } else if self.one_key_mode {
            let trig = if rt.appearance.one_key_trigger.is_empty() {
                "`"
            } else {
                rt.appearance.one_key_trigger.as_str()
            };
            snap.composing_text = format!("{trig}{}", self.one_key_input);
            snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
            snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
            snap.solid_highlight_ranges
                .push((0, snap.cursor_index_utf16));
        } else if !self.english_fallback_keys.is_empty() {
            snap.composing_text = self.english_fallback_keys.clone();
            snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
            snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
            if snap.cursor_index_utf16 > 0 {
                snap.solid_highlight_ranges
                    .push((0, snap.cursor_index_utf16));
                snap.candidate_header = snap.composing_text.clone();
            }
        } else if self.active_im == BLENDED_MIXED_ID && !self.generic_keys.is_empty() {
            if self.blended_is_ascii_token_mode() {
                let raw_pat: String = self.generic_raw_keys.iter().collect();
                snap.composing_text = raw_pat.clone();
                snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
                snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
                if snap.cursor_index_utf16 > 0 {
                    snap.solid_highlight_ranges
                        .push((0, snap.cursor_index_utf16));
                    snap.candidate_header = raw_pat;
                }
            } else {
                let pat: String = self.generic_keys.iter().collect();
                let bcfg = rt.blended_mixed_config();
                let pri_mod_id = bcfg.cangjie_module_id();
                let sec_mod_id = bcfg.secondary_cangjie_module_id();
                let allow_cj_rad = pat.len() <= 5
                    && !pat.contains('?')
                    && !pat.contains('*')
                    && (!pat.starts_with('z') || pat.starts_with("zx"));
                let matched_cin = if allow_cj_rad {
                    rt.lookup_cin_table(pri_mod_id)
                        .filter(|c| c.has_key_with_prefix(&pat))
                        .or_else(|| {
                            rt.lookup_cin_table(sec_mod_id)
                                .filter(|c| c.has_key_with_prefix(&pat))
                        })
                } else {
                    None
                };
                snap.composing_text = if let Some(cin) = matched_cin {
                    cin.combine_reading(&self.generic_keys, Some('?'), Some('*'))
                } else {
                    pat.clone()
                };
                snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
                snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
                if snap.cursor_index_utf16 > 0 {
                    snap.solid_highlight_ranges
                        .push((0, snap.cursor_index_utf16));
                    snap.candidate_header = pat;
                }
            }
        } else if self.active_im == "SmartCantonese" {
            let (text, cursor_u16, highlights) = self.cantonese.build_utf16_view();
            // Highlight trailing raw phonetic prefix (if any) as reading text for InputBufferWindow.
            let trailing_ascii_u16 = text
                .chars()
                .rev()
                .take_while(|c| c.is_ascii_alphabetic() || *c == '\'')
                .count();
            if trailing_ascii_u16 > 0 {
                let total_u16 = text.encode_utf16().count();
                snap.reading_range_utf16 =
                    (total_u16.saturating_sub(trailing_ascii_u16), trailing_ascii_u16);
            }
            snap.composing_text = text;
            snap.cursor_index_utf16 = cursor_u16;
            snap.solid_highlight_ranges = highlights;
            if !self.cantonese.is_empty() && !self.cantonese.is_marking() {
                snap.candidate_header = self.cantonese.formatted_preedit();
            }
        } else if self.active_im == "HanyuPinyin" {
            let preedit = self.pinyin.formatted_preedit();
            let u16_len = preedit.encode_utf16().count();
            snap.composing_text = preedit;
            snap.cursor_index_utf16 = u16_len;
            snap.reading_range_utf16 = (0, u16_len);
            if u16_len > 0 {
                snap.solid_highlight_ranges.push((0, u16_len));
                snap.candidate_header = snap.composing_text.clone();
            }
        } else if self.active_im == "SmartMandarin" {
            let active_reading = self.bpmf.composed_string();
            let reading_u16 = active_reading.encode_utf16().count();
            let (text, cursor_u16, highlights) = self.smart.build_utf16_view(&active_reading);
            if reading_u16 > 0 {
                snap.reading_range_utf16 =
                    (cursor_u16.saturating_sub(reading_u16), reading_u16);
            }
            snap.composing_text = text;
            snap.cursor_index_utf16 = cursor_u16;
            snap.solid_highlight_ranges = highlights;
        } else if self.active_im == "TraditionalMandarin" {
            snap.composing_text = self.bpmf.composed_string();
            snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
            snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
            if snap.cursor_index_utf16 > 0 {
                snap.solid_highlight_ranges
                    .push((0, snap.cursor_index_utf16));
            }
        } else if !self.generic_keys.is_empty() {
            let cfg = rt.generic_im_config(&self.active_im);
            let pat: String = self.generic_keys.iter().collect();
            let show_latin_en = rt.is_english_translation_enabled()
                && pat.bytes().all(|b| b.is_ascii_lowercase())
                && rt
                    .lookup_cin_table(&self.active_im)
                    .map(|c| {
                        let norm = EngineRuntime::normalize_generic_query_key(
                            &self.active_im,
                            c.as_ref(),
                            &pat,
                            cfg.match_zero_or_more_char,
                            cfg.use_uiojkl_stroke_keys,
                        );
                        !c.has_key_with_prefix(&norm)
                    })
                    .unwrap_or(false);
            let combined = if show_latin_en {
                pat.clone()
            } else {
                rt.lookup_cin_table(&self.active_im)
                    .map(|c| {
                        c.combine_reading_stroke5_aware(
                            &self.generic_keys,
                            cfg.match_one_char,
                            cfg.match_zero_or_more_char,
                            cfg.use_uiojkl_stroke_keys,
                        )
                    })
                    .unwrap_or_else(|| pat.clone())
            };
            snap.composing_text = combined;
            snap.cursor_index_utf16 = snap.composing_text.encode_utf16().count();
            snap.reading_range_utf16 = (0, snap.cursor_index_utf16);
            if snap.cursor_index_utf16 > 0 {
                snap.solid_highlight_ranges
                    .push((0, snap.cursor_index_utf16));
                if show_latin_en {
                    snap.candidate_header = pat;
                }
            }
        }

        if self.candidates.is_visible() {
            const DEFAULT_SEL_KEYS: [char; 10] = ['1', '2', '3', '4', '5', '6', '7', '8', '9', '0'];
            let all = self.candidates.all_texts();
            let all_ann = self.candidates.all_annotations();
            let pp = self.per_page();
            let pc = self.page_count();
            let page = self.cand_page.min(pc.saturating_sub(1));
            let start = page * pp;
            let end = (start + pp).min(all.len());
            snap.candidate_visible = true;
            snap.candidate_horizontal = rt.appearance.horizontal_candidate_panel;
            snap.current_page = page;
            snap.page_count = pc;
            snap.candidates_per_page = pp;
            snap.highlighted_candidate_index = self.cand_highlight.min(end.saturating_sub(start).saturating_sub(1));
            let live_cantonese_unfocused =
                matches!(self.candidates, CandidateState::Cantonese { focused: false, .. });
            let live_pinyin_unfocused =
                matches!(self.candidates, CandidateState::Pinyin { focused: false, .. });
            let live_generic_unfocused =
                matches!(self.candidates, CandidateState::Generic { live_compose: true, .. });
            let live_blended_unfocused =
                matches!(self.candidates, CandidateState::Blended { live_compose: true, .. });
            snap.candidate_in_control = !live_cantonese_unfocused
                && !live_pinyin_unfocused
                && !live_generic_unfocused
                && !live_blended_unfocused
                && !matches!(self.candidates, CandidateState::Associated(_));
            let mask_numeric_tones =
                live_cantonese_unfocused && rt.smart_cantonese_config().allow_numeric_tone_input;
            let mask_pinyin_tones = live_pinyin_unfocused
                && rt.hanyu_pinyin_config().allow_numeric_tone_input
                && self.pinyin.can_accept_tone_digit();
            snap.candidates = all[start..end].to_vec();
            if all_ann.len() == all.len() && all_ann[start..end].iter().any(|a| !a.is_empty()) {
                snap.candidate_annotations = all_ann[start..end].to_vec();
            }
            snap.selection_keys = (0..snap.candidates.len())
                .map(|i| {
                    let k = self
                        .cand_sel_keys
                        .get(i)
                        .copied()
                        .unwrap_or(DEFAULT_SEL_KEYS[i % 10]);
                    if live_cantonese_unfocused
                        && (k.is_ascii_alphabetic()
                            || (mask_numeric_tones
                                && k.is_ascii_digit()
                                && self.cantonese.can_accept_tone_digit(k)))
                    {
                        '\u{00B7}'
                    } else if live_pinyin_unfocused
                        && (k.is_ascii_alphabetic()
                            || (mask_pinyin_tones && ('1'..='5').contains(&k)))
                    {
                        '\u{00B7}'
                    } else if live_blended_unfocused && k.is_ascii_alphabetic() {
                        '\u{00B7}'
                    } else {
                        k
                    }
                })
                .collect();
            snap.all_candidates = all;
        }

        snap
    }
}

/// Safe recursive-descent arithmetic evaluator for `Ctrl+9` Evaluator filter.
fn eval_simple_arithmetic(expr: &str) -> Option<f64> {
    struct Parser<'a> {
        b: &'a [u8],
        p: usize,
    }
    impl<'a> Parser<'a> {
        fn skip_ws(&mut self) {
            while self.p < self.b.len() && self.b[self.p].is_ascii_whitespace() {
                self.p += 1;
            }
        }
        fn parse_expr(&mut self) -> Option<f64> {
            let mut lhs = self.parse_term()?;
            loop {
                self.skip_ws();
                if self.p >= self.b.len() {
                    break;
                }
                match self.b[self.p] {
                    b'+' => {
                        self.p += 1;
                        lhs += self.parse_term()?;
                    }
                    b'-' => {
                        self.p += 1;
                        lhs -= self.parse_term()?;
                    }
                    _ => break,
                }
            }
            Some(lhs)
        }
        fn parse_term(&mut self) -> Option<f64> {
            let mut lhs = self.parse_factor()?;
            loop {
                self.skip_ws();
                if self.p >= self.b.len() {
                    break;
                }
                match self.b[self.p] {
                    b'*' => {
                        self.p += 1;
                        lhs *= self.parse_factor()?;
                    }
                    b'/' => {
                        self.p += 1;
                        let rhs = self.parse_factor()?;
                        if rhs.abs() < 1e-12 {
                            return None;
                        }
                        lhs /= rhs;
                    }
                    _ => break,
                }
            }
            Some(lhs)
        }
        fn parse_factor(&mut self) -> Option<f64> {
            self.skip_ws();
            if self.p >= self.b.len() {
                return None;
            }
            if self.b[self.p] == b'-' {
                self.p += 1;
                return Some(-self.parse_factor()?);
            }
            if self.b[self.p] == b'+' {
                self.p += 1;
                return self.parse_factor();
            }
            if self.b[self.p] == b'(' {
                self.p += 1;
                let v = self.parse_expr()?;
                self.skip_ws();
                if self.p < self.b.len() && self.b[self.p] == b')' {
                    self.p += 1;
                    return Some(v);
                }
                return None;
            }
            let start = self.p;
            while self.p < self.b.len()
                && (self.b[self.p].is_ascii_digit() || self.b[self.p] == b'.')
            {
                self.p += 1;
            }
            if self.p == start {
                return None;
            }
            std::str::from_utf8(&self.b[start..self.p])
                .ok()?
                .parse::<f64>()
                .ok()
        }
    }
    if expr.is_empty() {
        return None;
    }
    let mut p = Parser {
        b: expr.as_bytes(),
        p: 0,
    };
    let val = p.parse_expr()?;
    p.skip_ws();
    if p.p == p.b.len() && val.is_finite() {
        Some(val)
    } else {
        None
    }
}

/// Converts an unsigned decimal number string (up to 12 integer digits) into Traditional
/// Chinese financial uppercase (`壹萬貳仟參佰肆拾伍`), Hong Kong Dollar cheque format
/// (`港幣壹萬貳仟參佰肆拾伍圓正`), standard Chinese numerals, and positional digits for the
/// offline `OneKey` command palette.
fn format_chinese_numerals(input: &str) -> Vec<(String, String)> {
    let mut parts = input.splitn(2, '.');
    let int_part = parts.next().unwrap_or("");
    let frac_part = parts.next();
    if int_part.is_empty() || int_part.len() > 12 || !int_part.chars().all(|c| c.is_ascii_digit()) {
        return Vec::new();
    }
    if let Some(f) = frac_part {
        if !f.chars().all(|c| c.is_ascii_digit()) || f.len() > 8 {
            return Vec::new();
        }
    }
    let Ok(val) = int_part.parse::<u64>() else {
        return Vec::new();
    };

    fn group_to_cn(n: u64, digits: &[char; 10], units: &[char; 4], omit_leading_one_ten: bool) -> String {
        let mut out = String::new();
        let d = [
            ((n / 1000) % 10) as usize,
            ((n / 100) % 10) as usize,
            ((n / 10) % 10) as usize,
            (n % 10) as usize,
        ];
        let mut need_zero = false;
        for i in 0..4 {
            if d[i] == 0 {
                if !out.is_empty() {
                    need_zero = true;
                }
            } else {
                if need_zero {
                    out.push(digits[0]);
                    need_zero = false;
                }
                if !(omit_leading_one_ten && i == 2 && d[i] == 1 && out.is_empty()) {
                    out.push(digits[d[i]]);
                }
                if units[i] != '\0' {
                    out.push(units[i]);
                }
            }
        }
        out
    }

    fn int_to_cn(val: u64, financial: bool) -> String {
        let digits: [char; 10] = if financial {
            ['零', '壹', '貳', '參', '肆', '伍', '陸', '柒', '捌', '玖']
        } else {
            ['零', '一', '二', '三', '四', '五', '六', '七', '八', '九']
        };
        let units: [char; 4] = if financial {
            ['仟', '佰', '拾', '\0']
        } else {
            ['千', '百', '十', '\0']
        };
        if val == 0 {
            return digits[0].to_string();
        }
        let sections = [
            (val / 100_000_000, '億'),
            ((val / 10_000) % 10_000, '萬'),
            (val % 10_000, '\0'),
        ];
        let mut out = String::new();
        let mut prev_nonzero = false;
        let mut pending_zero = false;
        for (idx, &(sec, sec_unit)) in sections.iter().enumerate() {
            if sec == 0 {
                if prev_nonzero {
                    pending_zero = true;
                }
                continue;
            }
            if prev_nonzero && (pending_zero || sec < 1000) {
                out.push(digits[0]);
            }
            let omit_one_ten = !financial && !prev_nonzero && idx == 2 && (10..20).contains(&sec);
            out.push_str(&group_to_cn(sec, &digits, &units, omit_one_ten));
            if sec_unit != '\0' {
                out.push(sec_unit);
            }
            prev_nonzero = true;
            pending_zero = false;
        }
        out
    }

    let fin_digits = ['零', '壹', '貳', '參', '肆', '伍', '陸', '柒', '捌', '玖'];
    let std_digits = ['〇', '一', '二', '三', '四', '五', '六', '七', '八', '九'];

    let mut fin = int_to_cn(val, true);
    let mut std_cn = int_to_cn(val, false);
    let mut hkd = format!("港幣{fin}圓");
    if let Some(f) = frac_part.filter(|s| !s.is_empty()) {
        fin.push('點');
        std_cn.push('點');
        for ch in f.chars() {
            let d = (ch as u8 - b'0') as usize;
            fin.push(fin_digits[d]);
            std_cn.push(std_digits[d]);
        }
        let f_bytes: Vec<usize> = f.bytes().map(|b| (b - b'0') as usize).collect();
        if let Some(&jiao) = f_bytes.first() {
            if jiao > 0 {
                hkd.push(fin_digits[jiao]);
                hkd.push('角');
            }
        }
        if let Some(&fen) = f_bytes.get(1) {
            if fen > 0 {
                hkd.push(fin_digits[fen]);
                hkd.push('分');
            }
        }
        if hkd.ends_with('圓') {
            hkd.push('正');
        }
    } else {
        hkd.push('正');
    }

    let mut pos_digits = String::new();
    for ch in input.chars() {
        if ch == '.' {
            pos_digits.push('點');
        } else {
            pos_digits.push(std_digits[(ch as u8 - b'0') as usize]);
        }
    }

    vec![
        (fin.clone(), fin),
        (hkd.clone(), hkd),
        (std_cn.clone(), std_cn),
        (pos_digits.clone(), pos_digits),
    ]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_evaluator_arithmetic() {
        assert_eq!(eval_simple_arithmetic("2+3*4"), Some(14.0));
        assert_eq!(eval_simple_arithmetic("(10-4)/2"), Some(3.0));
        assert_eq!(eval_simple_arithmetic("5/0"), None);
    }

    fn make_test_data_dir(base: &Path) -> PathBuf {
        let data_dir = base.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();
        let mut assoc = BTreeMap::new();
        assoc.insert("港".to_string(), "口,幣,島".to_string());
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "test-1.0".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .expect("build minimal klm");
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();
        data_dir
    }

    #[test]
    fn test_generic_module_management_and_mru_dynamic_order() {
        let root = std::env::temp_dir().join(format!("kk_generic_unit_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = make_test_data_dir(&root);
        let user_dir = root.join("user");
        let gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&gen_dir).unwrap();

        let hk_cin = "%gen_inp\n%ename HK\n%cname HK\n%selkey 123456789\n%keyname begin\nh h\nk k\na a\nb b\nc c\nd d\ne e\nf f\n%keyname end\n%chardef begin\nhk 香港\nhk 航空\nhk 許可\nabcdef 長詞測試\nha 哈\nhb 賀\n%chardef end\n";
        fs::write(gen_dir.join("HK.cin"), hk_cin).unwrap();

        // Screenshot 1: suppress all 4 built-in modules, keep only HK enabled, disable Ctrl+\.
        let loader_plist = r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>PrimaryInputMethod</key><string>SmartMandarin</string>
  <key>ToggleInputMethodWithControlBackslash</key><string>false</string>
  <key>ModulesSuppressedFromUI</key>
  <array>
    <string>SmartCantonese</string>
    <string>SmartMandarin</string>
    <string>TraditionalMandarin</string>
    <string>Generic-cj5-hk-cin</string>
    <string>Generic-simplex5-hk-cin</string>
    <string>Generic-cj-cin</string>
    <string>Generic-simplex-cin</string>
    <string>BlendedMixed</string>
    <string>Generic-stroke5-cin</string>
    <string>HanyuPinyin</string>
  </array>
</dict>
</plist>
"#;
        fs::write(user_dir.join("com.keykeywin.KeyKey.plist"), loader_plist).unwrap();

        // Screenshot 2: HK settings (Max=20, UseDynamicFrequency=true, ComposeWhileTyping=true, wildcards empty).
        let hk_plist = r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>MaximumRadicalLength</key><string>20</string>
  <key>ShouldCommitAtMaximumRadicalLength</key><string>false</string>
  <key>UseDynamicFrequency</key><string>true</string>
  <key>ClearReadingBufferAtCompositionError</key><string>false</string>
  <key>ComposeWhileTyping</key><string>true</string>
  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>
  <key>MatchOneChar</key><string></string>
  <key>MatchZeroOrMoreChar</key><string></string>
</dict>
</plist>
"#;
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-HK-cin.plist"),
            hk_plist,
        )
        .unwrap();

        {
            let mut rt = EngineRuntime::initialize(
                data_dir.clone(),
                user_dir.clone(),
                "zh_TW".to_string(),
            )
            .expect("init rt");
            assert_eq!(rt.primary_input_method(), "Generic-HK-cin");
            assert!(!rt.appearance_settings().toggle_im_with_ctrl_backslash);

            let mut sess = EngineSession::new();
            sess.activate(&mut rt);

            // Auto compose on typing: type 'h' then 'k' -> live candidates in static order [香港, 航空, 許可]
            let s1 = sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
            assert!(!s1.candidate_visible);
            let s2 = sess.handle_ov_key(&mut rt, b'k' as u32, 0, "");
            assert!(s2.candidate_visible);
            assert_eq!(s2.candidates, vec!["香港", "航空", "許可"]);

            // Pick #3 ('許可') -> must move to front on next typing!
            let s3 = sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
            assert_eq!(s3.committed_text, "許可");

            sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
            let s4 = sess.handle_ov_key(&mut rt, b'k' as u32, 0, "");
            assert_eq!(s4.candidates, vec!["許可", "香港", "航空"]);

            // Pick #3 ('航空') -> '航空' becomes #1, '許可' remains #2!
            let s5 = sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
            assert_eq!(s5.committed_text, "航空");

            sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
            let s6 = sess.handle_ov_key(&mut rt, b'k' as u32, 0, "");
            assert_eq!(s6.candidates, vec!["航空", "許可", "香港"]);

            // Pick #3 ('香港') -> original #1 returns immediately to #1!
            let s7 = sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
            assert_eq!(s7.committed_text, "香港");

            // 6-char code works with MaximumRadicalLength=20
            for b in b"abcdef" {
                sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            }
            let long_snap = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert_eq!(long_snap.committed_text, "長詞測試");
            sess.deactivate(&mut rt);
        }

        // Fresh runtime verifies SQLite persistence across restarts: [香港, 航空, 許可]
        {
            let mut rt2 = EngineRuntime::initialize(
                data_dir.clone(),
                user_dir.clone(),
                "zh_TW".to_string(),
            )
            .expect("init rt2");
            let mut sess2 = EngineSession::new();
            sess2.activate(&mut rt2);
            sess2.handle_ov_key(&mut rt2, b'h' as u32, 0, "");
            let snap = sess2.handle_ov_key(&mut rt2, b'k' as u32, 0, "");
            assert_eq!(snap.candidates, vec!["香港", "航空", "許可"]);
            sess2.deactivate(&mut rt2);
        }

        // Test UseSpaceAsFirstCandidateSelectionKey + ShouldCommitAtMaximumRadicalLength + shifted wildcard '?'
        let hk_plist2 = r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>MaximumRadicalLength</key><string>2</string>
  <key>ShouldCommitAtMaximumRadicalLength</key><string>true</string>
  <key>UseDynamicFrequency</key><string>false</string>
  <key>ComposeWhileTyping</key><string>false</string>
  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string>
  <key>MatchOneChar</key><string>?</string>
  <key>MatchZeroOrMoreChar</key><string>*</string>
</dict>
</plist>
"#;
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-HK-cin.plist"),
            hk_plist2,
        )
        .unwrap();
        {
            let mut rt3 = EngineRuntime::initialize(
                data_dir.clone(),
                user_dir.clone(),
                "zh_TW".to_string(),
            )
            .expect("init rt3");
            let mut sess3 = EngineSession::new();
            sess3.activate(&mut rt3);

            // ShouldCommitAtMaximumRadicalLength=true opens candidates immediately on 2nd char ('k')
            // and UseDynamicFrequency=false restores static .cin order [香港, 航空, 許可]
            sess3.handle_ov_key(&mut rt3, b'h' as u32, 0, "");
            let snap = sess3.handle_ov_key(&mut rt3, b'k' as u32, 0, "");
            assert!(snap.candidate_visible);
            assert_eq!(snap.candidates, vec!["香港", "航空", "許可"]);
            assert_eq!(snap.selection_keys[0], ' ');
            assert_eq!(snap.selection_keys[1], '1');

            // Pressing '1' picks 2nd candidate ('航空') when Space is 1st selection key!
            let pick2 = sess3.handle_ov_key(&mut rt3, b'1' as u32, 0, "");
            assert_eq!(pick2.committed_text, "航空");

            // Shifted wildcard '?' with MOD_SHIFT matches ha/hb/hk
            sess3.handle_ov_key(&mut rt3, b'h' as u32, 0, "");
            let wc = sess3.handle_ov_key(&mut rt3, b'?' as u32, MOD_SHIFT, "");
            assert!(!wc.committed_text.is_empty() || wc.composing_text.contains('?'));
            let wc_cand = sess3.handle_ov_key(&mut rt3, KEY_SPACE, 0, "");
            assert!(wc_cand.candidate_visible && wc_cand.candidates.contains(&"哈".to_string()));
            sess3.handle_ov_key(&mut rt3, KEY_ESC, 0, "");

            // Regression: when AssociatedPhrase is active, a normal commit of "香港" opens the
            // AssociatedPhrase popup for trailing '港' (["口", "幣", "島"]), whereas auto-committing
            // "香港" via a valid radical key ('h') must dismiss that popup before starting the new
            // Generic composition so Esc clears 'h' cleanly.
            rt3.loader_plist
                .root_mut()
                .set_string_array("ActivatedAroundFilters", vec!["AssociatedPhrase".to_string()]);
            // Positive control: Space commits "香港" and opens AssociatedPhrase candidates.
            sess3.handle_ov_key(&mut rt3, b'h' as u32, 0, "");
            let ctrl_panel = sess3.handle_ov_key(&mut rt3, b'k' as u32, 0, "");
            assert!(ctrl_panel.candidate_visible && ctrl_panel.candidates[0] == "香港");
            let ctrl_commit = sess3.handle_ov_key(&mut rt3, KEY_SPACE, 0, "");
            assert_eq!(ctrl_commit.committed_text, "香港");
            assert!(
                ctrl_commit.candidate_visible && ctrl_commit.candidates == vec!["口", "幣", "島"],
                "Positive control: committing 香港 with AssociatedPhrase active must open associated tails"
            );
            let dismiss_assoc = sess3.handle_ov_key(&mut rt3, KEY_ESC, 0, "");
            assert!(!dismiss_assoc.candidate_visible);

            // Non-panel radical auto-commit: pressing 'h' commits "香港" and starts "h" with no leaked popup.
            sess3.handle_ov_key(&mut rt3, b'h' as u32, 0, "");
            let open_panel = sess3.handle_ov_key(&mut rt3, b'k' as u32, 0, "");
            assert!(open_panel.candidate_visible && open_panel.candidates[0] == "香港");
            let auto_commit_next = sess3.handle_ov_key(&mut rt3, b'h' as u32, 0, "");
            assert_eq!(auto_commit_next.committed_text, "香港");
            assert_eq!(auto_commit_next.composing_text, "h");
            assert!(
                !auto_commit_next.candidate_visible,
                "AssociatedPhrase popup must not leak onto newly started Generic composition"
            );
            let esc_clear = sess3.handle_ov_key(&mut rt3, KEY_ESC, 0, "");
            assert!(esc_clear.composing_text.is_empty() && !esc_clear.candidate_visible);
            sess3.deactivate(&mut rt3);
        }

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_phase1_phase2_phase4_workflows() {
        let root = std::env::temp_dir().join(format!("kk_modern_unit_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);

        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let q_ni = BopomofoSyllable::from_composed_string("ㄋㄧˇ").absolute_order_string();
        let q_hao = BopomofoSyllable::from_composed_string("ㄏㄠˇ").absolute_order_string();
        let q_deng = BopomofoSyllable::from_composed_string("ㄉㄥˇ").absolute_order_string();
        let q_er = BopomofoSyllable::from_composed_string("ㄦˋ").absolute_order_string();
        let q_nihao = format!("{q_ni}{q_hao}");

        let mut unigrams = BTreeMap::new();
        unigrams.insert(
            q_ni.clone(),
            vec![
                ("你".to_string(), -2.0, -0.3),
                ("擬".to_string(), -2.5, -0.3),
                ("妳".to_string(), -2.6, -0.3),
            ],
        );
        unigrams.insert(
            q_hao.clone(),
            vec![
                ("好".to_string(), -2.0, -0.3),
                ("郝".to_string(), -3.0, -0.3),
                ("號".to_string(), -3.1, -0.3),
                ("豪".to_string(), -3.2, -0.3),
                ("毫".to_string(), -3.3, -0.3),
                ("浩".to_string(), -3.4, -0.3),
                ("耗".to_string(), -3.5, -0.3),
                ("皓".to_string(), -3.6, -0.3),
                ("昊".to_string(), -3.7, -0.3),
                ("鎬".to_string(), -3.8, -0.3),
            ],
        );
        unigrams.insert(
            q_nihao.clone(),
            vec![
                ("你好".to_string(), -1.5, -0.25),
                ("擬好".to_string(), -2.5, -0.25),
            ],
        );

        let mut bpmf_fwd = BTreeMap::new();
        bpmf_fwd.insert(q_ni.clone(), vec!["你".to_string(), "擬".to_string()]);
        bpmf_fwd.insert(q_deng.clone(), vec!["等".to_string()]);
        bpmf_fwd.insert(q_er.clone(), vec!["二".to_string()]);
        let mut bpmf_rev = BTreeMap::new();
        bpmf_rev.insert("日".to_string(), vec![BopomofoSyllable::from_composed_string("ㄖˋ").absolute_order_string()]);

        let cj_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie\n%keyname begin\na 日\no 人\nn 弓\nf 火\n%keyname end\n%chardef begin\na 日\nonf 你\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "test-2026".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd,
            bpmf_rev,
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();
        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_TW".to_string())
            .expect("init rt");
        assert_eq!(rt.primary_input_method(), DEFAULT_PRIMARY_INPUT_METHOD);
        assert!(rt.set_primary_input_method("SmartMandarin"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Mid-sentence Shift+Letter & MOD_NUMLOCK passthrough
        for b in b"su3cl3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'M' as u32, MOD_SHIFT, "");
        sess.handle_ov_key(&mut rt, b'2' as u32, MOD_NUMLOCK, "");
        let snap = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(snap.committed_text, "你好m2");

        // 2. RepeatLastCommitTextKey defaults disabled on fresh install, then repeats "你好m2" when opted in (`Ctrl+Alt+G`).
        assert!(!sess.test_ov_key(&mut rt, b'g' as u32, MOD_CTRL | MOD_ALT));
        let rep_default = sess.handle_ov_key(&mut rt, b'g' as u32, MOD_CTRL | MOD_ALT, "");
        assert!(!rep_default.handled && rep_default.committed_text.is_empty());
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartMandarin</string><key>RepeatLastCommitTextKey</key><string>g</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let rep = sess.handle_ov_key(&mut rt, b'g' as u32, MOD_CTRL | MOD_ALT, "");
        assert_eq!(rep.committed_text, "你好m2");

        // 3. Live Mark-mode tooltip & Ctrl+2 quick phrase save
        for b in b"su3cl3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let mark1 = sess.handle_ov_key(&mut rt, KEY_LEFT, MOD_SHIFT, "");
        assert!(mark1.tool_tip_text.contains("選取範圍"));
        let mark2 = sess.handle_ov_key(&mut rt, KEY_LEFT, MOD_SHIFT, "");
        assert!(mark2.tool_tip_text.contains("正在選取字詞組：「你好」"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, ""); // cancel mark
        sess.handle_ov_key(&mut rt, KEY_END, 0, ""); // return cursor to end of buffer
        let quick = sess.handle_ov_key(&mut rt, b'2' as u32, MOD_CTRL, "");
        assert!(quick.tool_tip_text.contains("已新增詞彙：你好"));

        // 4. `<` / `>` candidate paging and inline KEY_DELETE exclusion
        let open = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(open.candidate_visible && open.page_count >= 2 && open.current_page == 0);
        let p_next = sess.handle_ov_key(&mut rt, b'>' as u32, MOD_SHIFT, "");
        assert_eq!(p_next.current_page, 1);
        let p_prev = sess.handle_ov_key(&mut rt, b'<' as u32, MOD_SHIFT, "");
        assert_eq!(p_prev.current_page, 0);
        assert_eq!(p_prev.candidates[0], "你好");
        let after_del = sess.handle_ov_key(&mut rt, KEY_DELETE, 0, "");
        assert!(after_del.tool_tip_text.contains("已移除／排斥候選詞：你好"));
        assert!(!after_del.candidates.contains(&"你好".to_string()));
        sess.clear();

        // 5. Offline OneKey (opt-in via OneKeyTriggerKey=`): zero ROC/NTD dates/currency, Hong Kong DD/MM/YYYY + 港幣, double-backtick, calculator, Unicode, reverse lookup
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartMandarin</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let ok1 = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        assert!(ok1.candidate_visible && ok1.composing_text == "`");
        assert!(
            ok1.all_candidates
                .iter()
                .all(|c| !c.contains("民國") && !c.contains("中華民國")),
            "OneKey root menu must contain zero ROC date entries"
        );
        assert!(
            ok1.all_candidates.iter().any(|c| c.contains("DD/MM/YYYY")),
            "OneKey root menu must offer Hong Kong DD/MM/YYYY date format"
        );
        let dbl = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        assert_eq!(dbl.committed_text, "`");
        assert!(!dbl.candidate_visible);

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let d_snap = sess.handle_ov_key(&mut rt, b'd' as u32, 0, "");
        assert!(
            d_snap.candidate_visible
                && d_snap
                    .all_candidates
                    .iter()
                    .all(|c| !c.contains("民國") && !c.contains("中華民國"))
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut num_snap = StepSnapshot::default();
        for b in b"12345" {
            num_snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            num_snap
                .all_candidates
                .iter()
                .any(|c| c == "港幣壹萬貳仟參佰肆拾伍圓正"),
            "OneKey numerals must provide Hong Kong Dollar cheque format"
        );
        assert!(
            num_snap.all_candidates.iter().all(|c| !c.contains("新台幣")),
            "OneKey numerals must not output NTD currency"
        );
        let num_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(num_commit.committed_text, "壹萬貳仟參佰肆拾伍");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"=1250*1.05" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let calc_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(calc_commit.committed_text, "1312.5");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"u3007" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let uni_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(uni_commit.committed_text, "〇");

        // Explicit `u+3007` must reach Unicode hex branch rather than bare arithmetic.
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"u+3007" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let uni_plus_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(uni_plus_commit.committed_text, "〇");

        // Bare arithmetic still works when strictly arithmetic tokens (`25*4` -> `100`).
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"25*4" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let bare_calc = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(bare_calc.committed_text, "100");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut rev_snap = StepSnapshot::default();
        for b in b"bsu3" {
            rev_snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(rev_snap.candidate_visible && rev_snap.candidates[0].contains("倉頡:"));
        let rev_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(rev_commit.committed_text, "你");

        // Bopomofo reverse lookups containing `/` (ㄥ) or `-` (ㄦ) + digits must not be hijacked by calculator.
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"b2/3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let deng_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(deng_commit.committed_text, "等");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"b-4" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let er_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(er_commit.committed_text, "二");

        // 6. UserCannedMessages.plist live hot-reload into symbol_categories
        let user_canned_xml = r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>CannedMessages</key>
  <array>
    <dict>
      <key>Name</key><string>我的罐頭</string>
      <key>IsSymbolButtonList</key><string>false</string>
      <key>Messages</key>
      <array>
        <string>test@example.com</string>
      </array>
    </dict>
  </array>
</dict>
</plist>
"#;
        fs::write(user_dir.join("UserCannedMessages.plist"), user_canned_xml).unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        assert!(rt
            .symbol_categories()
            .iter()
            .any(|c| c.name == "我的罐頭" && c.items.contains(&"test@example.com".to_string())));

        sess.deactivate(&mut rt);
        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_hong_kong_cantonese_cin_workflow() {
        let root = std::env::temp_dir().join(format!(
            "kk_hk_cantonese_cin_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = make_test_data_dir(&root);
        let user_dir = root.join("user");
        let gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&gen_dir).unwrap();

        // Cantonese .cin with multi-char phrases, HKSCS Plane-2 SIP char 𨋢 (U+282E2), and no explicit plist!
        let cantonese_cin = "\
%gen_inp
%ename Cantonese
%tcname 廣東話
%selkey 123456789
%keyname begin
m m
g g
o o
i i
h h
e e
l l
p p
%keyname end
%chardef begin
m 唔
m 味
mg 五
mgoi 唔該
mgoi 唔該晒
heoi 去
heoi 墟
lip 𨋢
%chardef end
";
        fs::write(gen_dir.join("Cantonese.cin"), cantonese_cin).unwrap();

        // Case-sensitive custom .cin using %keep_key_case directive (no -casesensitive filename needed).
        let keep_case_cin = "\
%gen_inp
%ename KeepCaseHK
%tcname 大小寫表
%keep_key_case
%selkey 123456789
%keyname begin
a a
A A
%keyname end
%chardef begin
a 細階
A 大階
%chardef end
";
        fs::write(gen_dir.join("KeepCaseHK.cin"), keep_case_cin).unwrap();

        let mut rt = EngineRuntime::initialize(
            data_dir.clone(),
            user_dir.clone(),
            "zh_HK".to_string(),
        )
        .expect("init zh_HK rt");
        assert!(rt.set_primary_input_method("Generic-Cantonese-cin"));

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Default UseDynamicFrequency=true on newly imported custom .cin without explicit plist!
        for b in b"heoi" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let c1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(c1.candidate_visible && c1.candidates == vec!["去", "墟"]);

        // Single-press Backspace inside open non-live Generic candidate panel pops last key ('i' -> "heo")!
        let bs = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(!bs.candidate_visible && bs.composing_text == "heo");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        let c2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(c2.candidate_visible && c2.candidates == vec!["去", "墟"]);

        // Pick #2 ("墟") -> default MRU puts "墟" in front on next typing!
        let pick = sess.handle_ov_key(&mut rt, b'2' as u32, 0, "");
        assert_eq!(pick.committed_text, "墟");
        for b in b"heoi" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let c3 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(c3.candidates, vec!["墟", "去"]);

        // Shift+Letter inside open case-insensitive Generic candidate panel commits lowercase English cleanly!
        let shift_eng = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert_eq!(shift_eng.committed_text, "a");
        assert!(!shift_eng.candidate_visible && shift_eng.composing_text.is_empty());

        // 2. HKSCS Plane-2 SIP character (𨋢 U+282E2) commit + opt-in OneKey `u282E2` + `cmg*` wildcard search
        for b in b"lip" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let lift = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(lift.committed_text, "𨋢");

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-Cantonese-cin</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"u282E2" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let u_lift = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(u_lift.committed_text, "𨋢");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut wc_snap = StepSnapshot::default();
        for b in b"cmg*" {
            wc_snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            wc_snap.candidate_visible
                && wc_snap.all_candidates.iter().any(|c| c.starts_with("唔該") && c.contains("廣東話:mgoi")),
            "OneKey `cmg*` must match Cantonese .cin wildcard entries with custom .cin code label"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Multi-character Cantonese phrase reverse lookup + case-sensitive OneKey `cA`
        assert!(rt.set_reverse_lookup("ReverseLookup-Generic-Cantonese-cin"));
        assert!(rt.set_primary_input_method("Generic-KeepCaseHK-cin"));
        sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        let kc_upper = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(kc_upper.committed_text, "大階");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut kc_onekey = StepSnapshot::default();
        for b in b"cA" {
            kc_onekey = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            kc_onekey.candidate_visible && kc_onekey.candidates[0].starts_with("大階"),
            "OneKey `cA` must preserve uppercase for %keep_key_case custom .cin"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        let rev_phrase = rt.compute_reverse_lookup_tooltip("唔該", "Generic-KeepCaseHK-cin");
        assert!(
            rev_phrase.contains("廣東話反查 唔該: mgoi"),
            "ReverseLookup must match whole multi-char Cantonese .cin phrases: got {rev_phrase}"
        );
        let rev_hkscs = rt.compute_reverse_lookup_tooltip("𨋢", "Generic-KeepCaseHK-cin");
        assert!(
            rev_hkscs.contains("廣東話反查 𨋢: lip"),
            "ReverseLookup must match HKSCS Plane-2 SIP chars: got {rev_hkscs}"
        );

        // 4a. Alphabetic `%selkey asdfghjkl` in a case-insensitive Cantonese .cin:
        //     Shift+A must pass through as lowercase "a" rather than selecting 'a' (#1),
        //     while unshifted 's' still selects candidate #2.
        let alpha_sel_cin = "\
%gen_inp
%ename CantoneseAlphaSel
%tcname 廣東話字母選字
%selkey asdfghjkl
%keyname begin
h h
e e
o o
i i
%keyname end
%chardef begin
heoi 去
heoi 墟
%chardef end
";
        fs::write(gen_dir.join("CantoneseAlphaSel.cin"), alpha_sel_cin).unwrap();

        // 4b. Alphabetic `%selkey a123` in a `%keep_key_case` .cin with ComposeWhileTyping=true:
        //     Shift+A must compose uppercase radical 'A' ("aA" -> "大小混合") instead of folding
        //     onto lowercase selkey 'a', while unshifted 'a' still selects candidate #1.
        let keep_case_sel_cin = "\
%gen_inp
%ename KeepCaseSel
%tcname 大小寫選字
%keep_key_case
%selkey a123
%keyname begin
a a
A A
%keyname end
%chardef begin
a 細階
a 細二
aA 大小混合
%chardef end
";
        fs::write(gen_dir.join("KeepCaseSel.cin"), keep_case_sel_cin).unwrap();
        let keep_case_sel_plist = r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>ComposeWhileTyping</key>
  <string>true</string>
</dict>
</plist>
"#;
        fs::write(
            user_dir.join(format!("{LOADER_IDENTIFIER}.Generic-KeepCaseSel-cin.plist")),
            keep_case_sel_plist,
        )
        .unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));

        assert!(rt.set_primary_input_method("Generic-CantoneseAlphaSel-cin"));
        for b in b"heoi" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let alpha_open = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(alpha_open.candidate_visible && alpha_open.candidates == vec!["去", "墟"]);
        let alpha_shift_a = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert_eq!(
            alpha_shift_a.committed_text, "a",
            "Shift+A with %selkey asdfghjkl must pass through as lowercase English 'a'"
        );
        assert!(!alpha_shift_a.candidate_visible && alpha_shift_a.composing_text.is_empty());

        for b in b"heoi" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let alpha_open2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(alpha_open2.candidate_visible && alpha_open2.candidates == vec!["去", "墟"]);
        let alpha_pick_s = sess.handle_ov_key(&mut rt, b's' as u32, 0, "");
        assert_eq!(
            alpha_pick_s.committed_text, "墟",
            "Unshifted 's' with %selkey asdfghjkl must select candidate #2"
        );

        assert!(rt.set_primary_input_method("Generic-KeepCaseSel-cin"));
        let kcs_live = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(kcs_live.candidate_visible && kcs_live.candidates == vec!["細階", "細二"]);
        let kcs_shift_a = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(
            kcs_shift_a.committed_text.is_empty() && kcs_shift_a.composing_text == "aA",
            "Shift+A in %keep_key_case with %selkey a123 must compose radical 'A', not select 'a': got {:?}",
            kcs_shift_a
        );
        let kcs_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(kcs_commit.committed_text, "大小混合");

        let kcs_live2 = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(kcs_live2.candidate_visible && kcs_live2.candidates == vec!["細階", "細二"]);
        let kcs_sel_lower_a = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert_eq!(
            kcs_sel_lower_a.committed_text, "細階",
            "Unshifted 'a' in %keep_key_case with %selkey a123 must still select candidate #1"
        );

        sess.deactivate(&mut rt);
        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_smart_cantonese_yale_jyutping_and_hk_suite() {
        let root = std::env::temp_dir().join(format!(
            "kk_canto_hk_suite_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let mut unigrams = BTreeMap::new();
        unigrams.insert("@C:ngo".to_string(), vec![("我".to_string(), -2.1, -0.3)]);
        unigrams.insert("@C:hai".to_string(), vec![("係".to_string(), -2.2, -0.3)]);
        unigrams.insert("@C:nei".to_string(), vec![("你".to_string(), -2.2, -0.3)]);
        unigrams.insert("@C:hoeng".to_string(), vec![("香".to_string(), -2.6, -0.3)]);
        unigrams.insert("@C:gong".to_string(), vec![("港".to_string(), -2.6, -0.3)]);
        unigrams.insert("@C:jan".to_string(), vec![("人".to_string(), -2.4, -0.3)]);
        unigrams.insert("@C:m".to_string(), vec![("唔".to_string(), -2.2, -0.3)]);
        unigrams.insert("@C:goi".to_string(), vec![("該".to_string(), -2.8, -0.3)]);
        unigrams.insert("@C:saai".to_string(), vec![("晒".to_string(), -2.8, -0.3)]);
        unigrams.insert(
            "@C:jat".to_string(),
            vec![("一".to_string(), -2.1, -0.3), ("日".to_string(), -2.6, -0.3)],
        );
        unigrams.insert("@CT:jat1".to_string(), vec![("一".to_string(), -2.1, -0.3)]);
        unigrams.insert("@CT:jat6".to_string(), vec![("日".to_string(), -2.6, -0.3)]);
        unigrams.insert("@C:ngo-hai".to_string(), vec![("我係".to_string(), -1.9, -0.25)]);
        unigrams.insert("@C:hoeng-gong".to_string(), vec![("香港".to_string(), -1.8, -0.25)]);
        unigrams.insert(
            "@C:hoeng-gong-jan".to_string(),
            vec![("香港人".to_string(), -1.7, -0.25)],
        );
        unigrams.insert(
            "@C:m-goi-saai".to_string(),
            vec![("唔該晒".to_string(), -1.7, -0.25)],
        );
        unigrams.insert(
            "@C:zoeng-hok-jau".to_string(),
            vec![("張學友".to_string(), -1.7, -0.25)],
        );
        unigrams.insert(
            "@C:haang-gaai".to_string(),
            vec![("行街".to_string(), -2.1, -0.25)],
        );
        unigrams.insert(
            "@CI:mgs".to_string(),
            vec![("唔該晒\tm-goi-saai".to_string(), -1.7, -0.25)],
        );
        unigrams.insert(
            "@CI:zhj".to_string(),
            vec![("張學友\tzoeng-hok-jau".to_string(), -1.7, -0.25)],
        );
        unigrams.insert(
            "@CI:hg".to_string(),
            vec![
                ("香港\thoeng-gong".to_string(), -1.8, -0.25),
                ("行街\thaang-gaai".to_string(), -2.1, -0.25),
            ],
        );
        // Cross-scheme `OneKey` `` `ycyun `` collision guard: `@CI:cjun` would match `cyun` in Yale
        // if `probe.set_phonological_abbreviations(false)` were omitted, hijacking Jyutping `村`.
        unigrams.insert("@C:cyun".to_string(), vec![("村".to_string(), -2.3, -0.3)]);
        unigrams.insert(
            "@CI:cjun".to_string(),
            vec![("創業青年\tcong-jip-uk-nin".to_string(), -1.5, -0.25)],
        );
        unigrams.insert("@CR:村".to_string(), vec![("cyun1".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:日".to_string(), vec![("jat6".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:一".to_string(), vec![("jat1".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:香".to_string(), vec![("hoeng1".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:港".to_string(), vec![("gong2".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:人".to_string(), vec![("jan4".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:我".to_string(), vec![("ngo5".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:係".to_string(), vec![("hai6".to_string(), 0.0, 0.0)]);

        let relaxhk_cin = CinTable::parse_str(
            "Generic-Relaxhk-cin",
            "%gen_inp\n%ename RelaxHK\n%cname 鬆馳耶魯\n%tcname 鬆馳耶魯\n%scname 松驰耶鲁\n%selkey 1234567890\n%endkey 123456\n%keyname begin\nn n\ng g\no o\n1 1\n2 2\n%keyname end\n%chardef begin\nngo 我\nngo 傲\n%chardef end\n",
        )
        .unwrap();
        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5HK\n%tcname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\nh 竹\nd 木\na 日\n%keyname end\n%chardef begin\nhda 香\na 日\n%chardef end\n",
        )
        .unwrap();
        let q5_cin = CinTable::parse_str(
            "Generic-simplex5-hk-cin",
            "%gen_inp\n%ename Quick5HK\n%tcname 速成五代（香港）\n%selkey 123456789\n%keyname begin\nh 竹\na 日\n%keyname end\n%chardef begin\nha 白\nha 香\n%chardef end\n",
        )
        .unwrap();
        let cj_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie\n%tcname 倉頡\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        )
        .unwrap();
        let sx_cin = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename Simplex\n%tcname 簡易\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        )
        .unwrap();
        let st5_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename Stroke5\n%tcname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\nw 一\ns 丨\np 丿\na 丿\nn 丶\nd 丶\nz 乛\n%keyname end\n%chardef begin\nh 一\npn 人\npn 入\npn 八\npnh 今\npns 介\npnp 從\npnn 父\npnz 分\npnhh 全\npnhs 金\npnhp 企\npnhn 令\npnhz 合\nszhh 日\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "test-hk-2026".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![relaxhk_cin, cj5_cin, q5_cin, cj_cin, sx_cin, st5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();
        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init zh_HK rt");
        assert_eq!(rt.available_input_methods().len(), 11);
        assert_eq!(rt.available_input_methods()[1].identifier, "BlendedMixed");
        assert_eq!(rt.available_input_methods()[2].identifier, "Generic-Relaxhk-cin");
        assert_eq!(rt.available_input_methods()[2].localized_name, "鬆馳耶魯");
        assert_eq!(rt.available_input_methods()[8].identifier, "HanyuPinyin");

        // 1. SmartCantonese (default NewYale): continuous sentence + low-h + default-ON fuzzy/abbrev + explicit-OFF + OneKey `y`
        assert!(rt.smart_cantonese_config().fuzzy_lazy_sounds);
        assert!(rt.smart_cantonese_config().enable_phonological_abbreviations);
        assert!(rt.smart_cantonese_config().enable_mixed_phonological_abbreviations);
        assert!(rt.set_primary_input_method("SmartCantonese"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        for b in b"ngohaiheunggongyan" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sent = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(sent.committed_text, "我係香港人");

        // Yale low-register `-h`: `yaht` -> `日`
        for b in b"yaht" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let yaht = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(yaht.committed_text, "日");

        // `@CI:` initial abbreviations default ON out of the box, stay disabled when explicitly set OFF
        // (even if retired `EnableInitialAbbreviations=true` is present), and re-activate on `true`.
        for (seq, expected) in [("jhy", "張學友"), ("mgs", "唔該晒")] {
            for b in seq.as_bytes() {
                sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            }
            let ab_default = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
            assert_eq!(ab_default.committed_text, expected, "default-ON @CI: `{seq}`");
        }

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>FuzzyLazySounds</key><string>true</string><key>EnablePhonologicalAbbreviations</key><string>false</string><key>EnableInitialAbbreviations</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for (seq, disabled) in [("jhy", "張學友"), ("mgs", "唔該晒")] {
            for b in seq.as_bytes() {
                sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            }
            let ab_off = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
            assert_ne!(ab_off.committed_text, disabled, "explicit-OFF @CI: `{seq}`");
        }

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>FuzzyLazySounds</key><string>true</string><key>EnablePhonologicalAbbreviations</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for (seq, expected) in [("jhy", "張學友"), ("mgs", "唔該晒")] {
            for b in seq.as_bytes() {
                sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            }
            let ab_on = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
            assert_eq!(ab_on.committed_text, expected, "opt-in @CI: `{seq}`");
        }

        // Selecting `#2 行街` on `hg` records canonical `@C:haang-gaai` dynamic frequency so `hg` promotes
        // `行街` to `#1`, and pressing `Delete` on focused index 0 excludes `@C:haang-gaai` so `hg` returns `香港`.
        let mut hg_snap = StepSnapshot::default();
        for b in b"hg" {
            hg_snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(hg_snap.candidates.get(0).map(|s| s.as_str()), Some("香港"));
        assert_eq!(hg_snap.candidates.get(1).map(|s| s.as_str()), Some("行街"));
        let pick2 = sess.handle_ov_key(&mut rt, b'2' as u32, 0, "");
        assert_eq!(pick2.committed_text, "行街");
        for b in b"hg" {
            hg_snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(hg_snap.composing_text, "行街", "canonical @C: freq promotes 行街 on hg");
        assert_eq!(hg_snap.candidates.get(0).map(|s| s.as_str()), Some("行街"));
        sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        sess.handle_ov_key(&mut rt, KEY_UP, 0, "");
        let del_hg = sess.handle_ov_key(&mut rt, KEY_DELETE, 0, "");
        assert!(del_hg.handled && del_hg.composing_text == "香港");
        sess.clear();

        // Opt-in OneKey `yheunggong` offline Cantonese lookup + `ymgs` probe isolation (never matches `@CI:mgs`)
        // + `chda` HK Cangjie 5 + Cantonese Yale metadata
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut ok_y = StepSnapshot::default();
        for b in b"yheunggong" {
            ok_y = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(ok_y.candidate_visible && ok_y.candidates[0].starts_with("香港"));
        let ok_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(ok_commit.committed_text, "香港");

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut ok_ymgs = StepSnapshot::default();
        for b in b"ymgs" {
            ok_ymgs = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            !ok_ymgs.candidates.iter().any(|c| c.starts_with("唔該晒")),
            "OneKey `y` probe must disable `@CI:` abbreviations, got: {:?}",
            ok_ymgs.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Switch to strict Yale and verify cross-scheme `OneKey` `` `ycyun `` still resolves
        // Jyutping `村` instead of being hijacked by `@CI:cjun` (`創業青年`) on the earlier Yale probe.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string><key>EnablePhonologicalAbbreviations</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut ok_ycyun = StepSnapshot::default();
        for b in b"ycyun" {
            ok_ycyun = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            ok_ycyun.candidate_visible
                && ok_ycyun.candidates.first().map(|c| c.starts_with("村")).unwrap_or(false)
                && !ok_ycyun.candidates.iter().any(|c| c.starts_with("創業青年")),
            "OneKey `ycyun` under Yale must disable @CI: and fall through to Jyutping 村, got: {:?}",
            ok_ycyun.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        // Verify independent `EnableMixedPhonologicalAbbreviations` plist loading (default ON,
        // explicit OFF disables `hgong` -> `香港`, and mixed-only ON decodes `hgong` -> `香港`
        // without enabling pure all-onset `mgs` -> `唔該晒`).
        assert!(rt.smart_cantonese_config().enable_mixed_phonological_abbreviations);
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>EnablePhonologicalAbbreviations</key><string>false</string><key>EnableMixedPhonologicalAbbreviations</key><string>false</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(!rt.smart_cantonese_config().enable_mixed_phonological_abbreviations);
        let mut mixed_off_hk = StepSnapshot::default();
        for b in b"hgong" {
            mixed_off_hk = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_ne!(
            mixed_off_hk.composing_text, "香港",
            "Explicit EnableMixedPhonologicalAbbreviations=false must disable `hgong` -> `香港`"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>EnablePhonologicalAbbreviations</key><string>false</string><key>EnableMixedPhonologicalAbbreviations</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(rt.smart_cantonese_config().enable_mixed_phonological_abbreviations);
        assert!(!rt.smart_cantonese_config().enable_phonological_abbreviations);
        let mut mixed_mgs = StepSnapshot::default();
        for b in b"mgs" {
            mixed_mgs = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_ne!(
            mixed_mgs.composing_text, "唔該晒",
            "EnableMixedPhonologicalAbbreviations alone must not decode pure all-onset `mgs`"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        let mut mixed_hk = StepSnapshot::default();
        for b in b"hgong" {
            mixed_hk = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(
            mixed_hk.composing_text, "香港",
            "EnableMixedPhonologicalAbbreviations=true must decode `hgong` -> `香港`"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>FuzzyLazySounds</key><string>true</string><key>EnablePhonologicalAbbreviations</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);

        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let mut ok_c = StepSnapshot::default();
        for b in b"chda" {
            ok_c = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            ok_c.candidate_visible
                && ok_c.candidates[0].starts_with("香")
                && ok_c.candidates[0].contains("倉頡:竹木日")
                && ok_c.candidates[0].contains("速成:竹日")
                && ok_c.candidates[0].contains("耶魯:"),
            "OneKey `chda` must surface HK CJ5 + Quick5 + Cantonese Yale metadata, got {:?}",
            ok_c.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2. Quick 5 HK (`Generic-simplex5-hk-cin`) default MRU + ReverseLookup-Cantonese-Yale
        assert!(rt.set_reverse_lookup("ReverseLookup-Cantonese-Yale"));
        assert!(rt.set_primary_input_method("Generic-simplex5-hk-cin"));
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        let q5_open = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert_eq!(q5_open.candidates, vec!["白", "香"]);
        let q5_pick = sess.handle_ov_key(&mut rt, b'2' as u32, 0, "");
        assert_eq!(q5_pick.committed_text, "香");
        assert!(
            q5_pick.tool_tip_text.contains("耶魯反查 香") && q5_pick.tool_tip_text.contains("heung1"),
            "got tooltip: {}",
            q5_pick.tool_tip_text
        );
        // Next typing of `ha` must promote `香` to #1 via default MRU!
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        let q5_mru = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert_eq!(q5_mru.candidates, vec!["香", "白"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. 5-Stroke (`Generic-stroke5-cin`) triple keymaps: `pn` (hspnz), `ad` (wsadz), and
        //    `lu` (macOS/G6 jklui) all produce `人`, plus `o` acts as `*` wildcard (`luoi` -> 分/合)
        //    and disables cleanly when `MatchZeroOrMoreChar` is cleared.
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.handle_ov_key(&mut rt, b'p' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'n' as u32, 0, "");
        let st_hspnz = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(st_hspnz.committed_text, "人");

        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'd' as u32, 0, "");
        let st_wsadz = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(st_wsadz.committed_text, "人");

        for ch in [b'j', b'k', b'l', b'u', b'i', b'o'] {
            assert!(
                sess.test_ov_key(&mut rt, ch as u32, 0),
                "Generic-stroke5-cin must accept jkluio key '{}'",
                ch as char
            );
        }
        sess.handle_ov_key(&mut rt, b'l' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'u' as u32, 0, "");
        let st_jklui = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(st_jklui.committed_text, "人");

        let mut st_ri = StepSnapshot::default();
        for ch in b"kijj" {
            st_ri = sess.handle_ov_key(&mut rt, *ch as u32, 0, "");
        }
        assert_eq!(st_ri.composing_text, "丨乛一一");
        let st_ri_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(st_ri_commit.committed_text, "日");

        let mut st_wc = StepSnapshot::default();
        for ch in b"luoi" {
            st_wc = sess.handle_ov_key(&mut rt, *ch as u32, 0, "");
        }
        assert_eq!(st_wc.composing_text, "丿丶＊乛");
        assert!(
            st_wc.all_candidates.iter().any(|c| c == "分")
                && st_wc.all_candidates.iter().any(|c| c == "合"),
            "jkluio wildcard `luoi` (pn*z) must surface both 分 and 合, got {:?}",
            st_wc.all_candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        let st5_plist = user_dir.join("com.keykeywin.KeyKey.Generic-stroke5-cin.plist");
        fs::write(
            &st5_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n  <key>MatchZeroOrMoreChar</key><string></string>\n</dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(
            !sess.test_ov_key(&mut rt, b'o' as u32, 0),
            "Stroke5 `o` wildcard alias must disable when MatchZeroOrMoreChar is empty"
        );
        assert!(
            !sess.handle_ov_key(&mut rt, b'o' as u32, 0, "").handled,
            "Stroke5 `o` must pass through when MatchZeroOrMoreChar is empty"
        );
        sess.handle_ov_key(&mut rt, b'l' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'u' as u32, 0, "");
        assert_eq!(
            sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text,
            "人"
        );
        let _ = fs::remove_file(&st5_plist);
        rt.check_and_reload_config_if_needed(true, false);

        // 4. Multi-page live custom `.cin` with `UseSpaceAsFirstCandidateSelectionKey=false` must
        //    keep Space paging (only `Generic-stroke5-cin` commits highlighted on Space while live).
        let gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&gen_dir).unwrap();
        let live_cin = "%gen_inp\n%ename LiveCustom\n%tcname 自訂分頁\n%selkey 123456789\n%keyname begin\na a\n%keyname end\n%chardef begin\na 一\na 二\na 三\na 四\na 五\na 六\na 七\na 八\na 九\na 十\na 十一\na 十二\n%chardef end\n";
        fs::write(gen_dir.join("LiveCustom.cin"), live_cin).unwrap();
        let live_plist = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n  <key>ComposeWhileTyping</key><string>true</string>\n  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>\n</dict></plist>\n";
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-LiveCustom-cin.plist"),
            live_plist,
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(rt.set_primary_input_method("Generic-LiveCustom-cin"));
        let lc_open = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(lc_open.candidate_visible && lc_open.current_page == 0 && lc_open.page_count == 2);
        let lc_page2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(
            lc_page2.committed_text.is_empty()
                && lc_page2.candidate_visible
                && lc_page2.current_page == 1,
            "Live custom .cin must keep Space paging when Space selection is disabled"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.deactivate(&mut rt);

        // 5. Legacy pre-suite KLM lacking HK `.cin` tables must NOT advertise unbacked tables.
        let legacy_data = make_test_data_dir(&root.join("legacy"));
        let legacy_user = root.join("legacy_user");
        fs::create_dir_all(&legacy_user).unwrap();
        let mut legacy_rt =
            EngineRuntime::initialize(legacy_data, legacy_user, "zh_HK".to_string())
                .expect("init legacy rt");
        assert!(
            !legacy_rt
                .available_input_methods()
                .iter()
                .any(|m| m.identifier == "Generic-stroke5-cin"),
            "Unbacked Stroke5 must not be advertised against pre-suite KLM"
        );
        assert!(!legacy_rt.set_primary_input_method("Generic-stroke5-cin"));
        drop(legacy_rt);
        drop(sess);
        drop(rt);

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_chinese_converter_toggle_key_disabled_and_default() {
        let root = std::env::temp_dir().join(format!(
            "keykey_rust_simp_key_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = make_test_data_dir(&root);
        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        assert!(!rt.appearance_settings().show_notify_window);
        assert!(
            rt.appearance_settings().ignore_shift_toggle,
            "Shift Chinese/English toggle must default disabled for 1st-time users"
        );
        assert_eq!(
            rt.appearance_settings().chinese_converter_toggle_key,
            "",
            "Ctrl+Alt+S Simplified toggle must default disabled for 1st-time users"
        );
        assert_eq!(
            rt.appearance_settings().repeat_last_commit_text_key,
            "",
            "Ctrl+Alt+G repeat-last-commit must default disabled for 1st-time users"
        );
        assert_eq!(rt.appearance_settings().one_key_trigger, "", "OneKey must be disabled by default");

        // Verify One-Key Space lock (when explicitly opted in) and Ctrl+9 entry stay quiet (zero unsolicited tutorial tooltips).
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        let eval_open = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_CTRL, "");
        assert!(eval_open.handled && eval_open.tool_tip_text.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        let plist_path = user_dir.join("com.keykeywin.KeyKey.plist");
        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let one_key = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        assert!(one_key.handled && one_key.candidate_visible && one_key.tool_tip_text.is_empty());
        let one_key_lock = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(one_key_lock.handled && one_key_lock.tool_tip_text.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ChineseConverterToggleKey</key><string>s</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(rt.appearance_settings().chinese_converter_toggle_key, "s");

        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ChineseConverterToggleKey</key><string></string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(rt.appearance_settings().chinese_converter_toggle_key, "");

        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ChineseConverterToggleKey</key><string>None</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(rt.appearance_settings().chinese_converter_toggle_key, "");

        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ChineseConverterToggleKey</key><string>K</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(rt.appearance_settings().chinese_converter_toggle_key, "k");
        drop(sess);
        drop(rt);

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_soul_fidelity_cantonese_generic_assoc_and_onekey() {
        let root = std::env::temp_dir().join(format!(
            "kk_soul_fidelity_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie 5 (HK)\n%tcname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nb 月\n%keyname end\n%chardef begin\na 日\na 曰\nab 明\n%chardef end\n",
        )
        .unwrap();
        let mut assoc = BTreeMap::new();
        assoc.insert(
            "港".to_string(),
            "島,鐵,幣,口,人,大,府,股,元,督,商,澳".to_string(),
        );
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.1.0-soul".to_string(),
            unigrams: BTreeMap::from([
                ("@C:hoeng-gong".to_string(), vec![("香港".to_string(), -2.0, 0.0)]),
                ("@C:hoeng".to_string(), vec![("香".to_string(), -2.5, 0.0), ("鄉".to_string(), -3.0, 0.0)]),
                ("@C:gong".to_string(), vec![("港".to_string(), -2.5, 0.0), ("講".to_string(), -3.0, 0.0)]),
                ("@CR:香".to_string(), vec![("hoeng1".to_string(), 0.0, 0.0)]),
                ("@CR:港".to_string(), vec![("gong2".to_string(), 0.0, 0.0)]),
                ("_ctrl_,".to_string(), vec![("，".to_string(), 0.0, 0.0)]),
            ]),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();
        // Enable AssociatedPhrase + ReverseLookup-Cantonese-Yale
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
  <key>PrimaryInputMethod</key><string>SmartCantonese</string>
  <key>UiLanguage</key><string>en</string>
  <key>OneKeyTriggerKey</key><string>`</string>
  <key>ActivatedAroundFilters</key><array>
    <string>AssociatedPhrase</string>
    <string>ReverseLookup-Cantonese-Yale</string>
  </array>
</dict></plist>"#,
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        // 1. UiLanguage synced runtime locale -> en symbol category name
        assert_eq!(rt.symbol_categories()[0].name, "Common Punctuation");

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 2. SmartCantonese Shift+Letter uppercase default = true
        let up = sess.handle_ov_key(&mut rt, b'H' as u32, MOD_SHIFT, "");
        assert_eq!(up.committed_text, "H");

        // 3. SmartCantonese Shift+Enter commits raw ASCII (both direct AND with candidate panel open)
        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let raw_ascii = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert_eq!(raw_ascii.committed_text, "heunggong");

        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let opened_canto = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(opened_canto.candidate_visible);
        let raw_ascii_from_panel = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert_eq!(raw_ascii_from_panel.committed_text, "heunggong");
        assert!(!raw_ascii_from_panel.candidate_visible);

        // Reverse lookup does not join characters across ASCII gaps ("香ABC港" must not label "香港")
        let gap_tip = rt.compute_reverse_lookup_tooltip("香ABC港", "Generic-cj5-hk-cin");
        assert!(!gap_tip.contains("香港"));

        // 4. SmartCantonese cursor-back Space opens candidates + `<`/`>` -> `《`/`》`
        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, KEY_LEFT, 0, "");
        let open_cand = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(open_cand.candidate_visible, "Space with cursor before end must open candidate panel");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_END, 0, "");
        let book_open = sess.handle_ov_key(&mut rt, b'<' as u32, MOD_SHIFT, "");
        assert_eq!(book_open.composing_text, "香港《");
        let book_close = sess.handle_ov_key(&mut rt, b'>' as u32, MOD_SHIFT, "");
        assert_eq!(book_close.composing_text, "香港《》");
        let commit_cn = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(commit_cn.committed_text, "香港《》");

        // 5. Associated Phrases publish `!@#$%^&*(` keys and support PageDown paging
        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let after_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(after_commit.committed_text, "香港");
        assert!(after_commit.candidate_visible, "Associated Phrases panel should appear after committing 香港");
        assert_eq!(after_commit.selection_keys[0], '!');
        assert!(after_commit.page_count >= 2);
        let paged = sess.handle_ov_key(&mut rt, KEY_PAGE_DOWN, 0, "");
        assert!(paged.candidate_visible && paged.current_page == 1, "PageDown must advance Associated Phrases page");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 6. One-Key root uses `·` bullets, Down locks with `1..`, Space commits root highlight
        let ok_root = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        assert!(ok_root.candidate_visible && ok_root.selection_keys[0] == '·');
        let ok_lock = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(ok_lock.candidate_visible && ok_lock.selection_keys[0] == '1');
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        let ok_space = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(ok_space.handled && !ok_space.candidate_visible, "Space at One-Key root commits highlighted item");

        // 7. Generic Chinese-mode full-width punctuation & open-panel punctuation auto-commit
        assert!(rt.set_primary_input_method("Generic-cj5-hk-cin"));
        sess.deactivate(&mut rt);
        sess.activate(&mut rt);
        let qmark = sess.handle_ov_key(&mut rt, b'?' as u32, MOD_SHIFT, "");
        assert_eq!(qmark.committed_text, "？");
        // Once a radical is buffered, `?` still serves as wildcard (`a?` -> `明`)
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'?' as u32, MOD_SHIFT, "");
        let wc_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(wc_commit.committed_text, "明");
        // Type 'a' -> Space opens 2-candidate panel [日, 曰] -> pressing ',' auto-commits 日＋，
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let panel = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(panel.candidate_visible);
        let auto_commit = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        assert_eq!(auto_commit.committed_text, "日，");
        assert!(!auto_commit.candidate_visible);
        let rep = sess.repeat_last_commit(&mut rt);
        assert_eq!(rep.committed_text, "日，", "Repeat Last Commit must repeat candidate + punctuation together");

        // Removing UiLanguage restores original startup_locale ("zh_HK")
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(rt.locale(), "zh_HK");
        assert_eq!(rt.symbol_categories()[0].name, "常用標點");

        // Issue #11 / upstream OVIMGeneric.cpp:372, 487: Generic .cin tables pass idle Ctrl+punctuation
        // straight through to editors (`Ctrl+,`, `Ctrl+.`, `Ctrl+[`, `Ctrl+]`, `Ctrl+Shift+/`).
        for (kc, mods) in [
            (b',' as u32, MOD_CTRL),
            (b'.' as u32, MOD_CTRL),
            (b'[' as u32, MOD_CTRL),
            (b']' as u32, MOD_CTRL),
            (b'?' as u32, MOD_CTRL | MOD_SHIFT),
        ] {
            assert!(!sess.test_ov_key(&mut rt, kc, mods));
            let idle_ctrl = sess.handle_ov_key(&mut rt, kc, mods, "");
            assert!(!idle_ctrl.handled && idle_ctrl.committed_text.is_empty());
        }

        // Open Generic candidate panel + Ctrl+, beeps and preserves the open panel (no spurious `_ctrl_*` commit)
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let panel2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(panel2.candidate_visible);
        sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        let ctrl_panel = sess.handle_ov_key(&mut rt, b',' as u32, MOD_CTRL, "");
        assert!(ctrl_panel.handled && ctrl_panel.beep && ctrl_panel.committed_text.is_empty() && ctrl_panel.candidate_visible);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Buffered radicals + Ctrl+, beeps and preserves radicals (OVIMGeneric.cpp:487)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj5-hk-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ClearReadingBufferAtCompositionError</key><string>false</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        let buffered_ctrl = sess.handle_ov_key(&mut rt, b',' as u32, MOD_CTRL, "");
        assert!(buffered_ctrl.handled && buffered_ctrl.beep && buffered_ctrl.committed_text.is_empty());
        assert!(!buffered_ctrl.composing_text.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 8. Generic residue_composing_text returns empty (so CapsLock mid-radical discards cleanly)
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(sess.residue_composing_text(&rt).is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 9. Tier 1 UiLocale (`zh-CN` hyphen vs `zh_CN` underscore & `en`), Shift+Enter edge cases,
        //    and Cantonese punctuation candidate Delete guard.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>UiLanguage</key><string>zh-CN</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let ims_cn = rt.available_input_methods();
        assert_eq!(
            ims_cn.iter().find(|m| m.identifier == "SmartCantonese").map(|m| m.localized_name.as_str()),
            Some("智慧粤语")
        );
        assert_eq!(
            ims_cn.iter().find(|m| m.identifier == "TraditionalMandarin").map(|m| m.localized_name.as_str()),
            Some("传统注音")
        );
        sess.deactivate(&mut rt);
        sess.activate(&mut rt);
        let ok_cn = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        assert!(ok_cn.candidates.iter().any(|c| c.contains("当前时间")));
        assert!(ok_cn.candidates.iter().any(|c| c.contains("全角左单引号")));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // English locale One-Key & Cantonese action tooltips
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>UiLanguage</key><string>en</string></dict></plist>\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ShiftKeyAlwaysCommitUppercaseCharacters</key><string>false</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.deactivate(&mut rt);
        sess.activate(&mut rt);
        // Shift+Letter preserves uppercase in raw_ascii_text even when ShiftKeyAlwaysCommitUppercaseCharacters=false
        for b in b"heung" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'H' as u32, MOD_SHIFT, "");
        sess.handle_ov_key(&mut rt, b'k' as u32, 0, "");
        let raw_shift_enter = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert_eq!(raw_shift_enter.committed_text, "heungHk");

        // Shift+Enter while marking a phrase commits raw ASCII instead of saving phrase
        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let mark_step = sess.handle_ov_key(&mut rt, KEY_LEFT, MOD_SHIFT, "");
        assert!(mark_step.tool_tip_text.contains("Selection") || mark_step.tool_tip_text.contains("Selected"));
        let mark_shift_enter = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert_eq!(mark_shift_enter.committed_text, "heunggong");

        // Delete on Cantonese punctuation candidate beeps with zero false exclusion tooltip
        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        let p_open = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(p_open.candidate_visible);
        let p_del = sess.handle_ov_key(&mut rt, KEY_DELETE, 0, "");
        assert!(p_del.beep && p_del.tool_tip_text.is_empty(), "Punctuation Delete must beep silently without false exclusion toast");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        drop(sess);
        drop(rt);

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_unsignaled_cross_process_module_plist_hot_reload() {
        let root = std::env::temp_dir().join(format!(
            "kk_unsignaled_reload_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.1.0-reload".to_string(),
            unigrams: BTreeMap::from([
                ("@C:hoeng".to_string(), vec![("香".to_string(), -2.0, 0.0)]),
                ("@C:gong".to_string(), vec![("港".to_string(), -2.0, 0.0)]),
                ("@C:hoeng-gong".to_string(), vec![("香港".to_string(), -1.5, 0.0)]),
                ("@CR:香".to_string(), vec![("hoeng1".to_string(), 0.0, 0.0)]),
                ("@CR:港".to_string(), vec![("gong2".to_string(), 0.0, 0.0)]),
            ]),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            assoc: BTreeMap::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();
        let canto_plist = user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist");
        fs::write(
            &canto_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh-HK".to_string()).expect("runtime ok");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // Verify initial Yale works (`heunggong` -> 香港)
        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let yale_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(yale_commit.committed_text, "香港");

        // Switch away to SmartMandarin so SmartCantonese is a loaded NON-active module_plist,
        // then simulate Preferences saving SmartCantonese=Jyutping while Process A consumed the named event.
        assert!(rt.set_primary_input_method("SmartMandarin"));
        fs::write(
            &canto_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Jyutping</string></dict></plist>\n",
        )
        .unwrap();
        rt.last_reload_check_tick = 0;
        let changed = rt.check_and_reload_config_if_needed(false, false);
        assert!(
            changed,
            "Unsignaled idle poll must detect modified loaded module_plist even when another module is active"
        );
        assert_eq!(
            rt.module_plist_root("SmartCantonese")
                .and_then(|r| r.get_str("RomanizationScheme")),
            Some("Jyutping")
        );
        drop(sess);
        drop(rt);

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_live_cantonese_progressive_selection_frequency_and_tone_letters() {
        let root = std::env::temp_dir().join(format!(
            "kk_canto_live_freq_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.1.0-live-canto".to_string(),
            unigrams: BTreeMap::from([
                (
                    "@C:sik".to_string(),
                    vec![
                        ("食".to_string(), -2.0, 0.0),
                        ("色".to_string(), -2.5, 0.0),
                        ("識".to_string(), -3.0, 0.0),
                        ("惜".to_string(), -3.5, 0.0),
                        ("息".to_string(), -4.0, 0.0),
                        ("釋".to_string(), -4.5, 0.0),
                        ("式".to_string(), -5.0, 0.0),
                        ("飾".to_string(), -5.5, 0.0),
                        ("適".to_string(), -6.0, 0.0),
                        ("錫".to_string(), -6.5, 0.0),
                        ("淅".to_string(), -7.0, 0.0),
                    ],
                ),
                (
                    "@CT:sik1".to_string(),
                    vec![
                        ("色".to_string(), -2.5, 0.0),
                        ("識".to_string(), -3.0, 0.0),
                        ("惜".to_string(), -3.5, 0.0),
                    ],
                ),
                (
                    "@CT:sik6".to_string(),
                    vec![("食".to_string(), -2.0, 0.0)],
                ),
                (
                    "@C:faan".to_string(),
                    vec![
                        ("飯".to_string(), -2.0, 0.0),
                        ("返".to_string(), -2.5, 0.0),
                        ("番".to_string(), -3.0, 0.0),
                    ],
                ),
                (
                    "@C:sik-faan".to_string(),
                    vec![("食飯".to_string(), -1.5, 0.0)],
                ),
                (
                    "@C:hoeng".to_string(),
                    vec![("香".to_string(), -2.0, 0.0)],
                ),
                (
                    "@C:gong".to_string(),
                    vec![("港".to_string(), -2.0, 0.0)],
                ),
                (
                    "@C:hoeng-gong".to_string(),
                    vec![("香港".to_string(), -1.5, 0.0)],
                ),
                (
                    "@C:jat".to_string(),
                    vec![("一".to_string(), -2.0, 0.0), ("日".to_string(), -2.5, 0.0)],
                ),
                (
                    "@CT:jat1".to_string(),
                    vec![("一".to_string(), -2.0, 0.0)],
                ),
                (
                    "@CT:jat6".to_string(),
                    vec![("日".to_string(), -2.5, 0.0)],
                ),
                ("@CR:食".to_string(), vec![("sik6".to_string(), 0.0, 0.0)]),
                ("@CR:色".to_string(), vec![("sik1".to_string(), 0.0, 0.0)]),
                ("@CR:識".to_string(), vec![("sik1".to_string(), 0.0, 0.0)]),
                ("@CR:一".to_string(), vec![("jat1".to_string(), 0.0, 0.0)]),
                ("@CR:日".to_string(), vec![("jat6".to_string(), 0.0, 0.0)]),
            ]),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            assoc: BTreeMap::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        // Verify floating bar appearance defaults
        assert!(rt.appearance_settings().show_floating_bar);
        assert!(!rt.appearance_settings().floating_bar_mini_mode);
        assert_eq!(rt.appearance_settings().floating_bar_pos_x, -1);
        assert_eq!(rt.appearance_settings().floating_bar_pos_y, -1);

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Live zero-flicker candidate window on EVERY keystroke including incomplete prefix "h" & "heun"
        let s_h = sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        assert!(s_h.candidate_visible && !s_h.candidates.is_empty(), "Incomplete prefix 'h' must show live completions");
        // Selecting an incomplete prefix completion (`h` -> `香`) must commit `香` (NOT raw `'h'`)!
        let h_commit = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(h_commit.committed_text, "香", "Selecting incomplete prefix completion must commit the Chinese candidate");
        assert!(!h_commit.candidate_visible);

        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        for b in b"eun" {
            let step = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            assert!(step.candidate_visible && !step.candidates.is_empty(), "Mid-syllable typing must never flicker empty");
        }
        // cancel_candidates() dismisses candidate panel WITHOUT clearing preedit
        let cc = sess.cancel_candidates(&mut rt);
        assert!(!cc.candidate_visible && cc.composing_text == "heun", "cancel_candidates() must keep preedit intact");
        // Single-press Esc clears live typing immediately
        let esc1 = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        assert!(esc1.composing_text.is_empty() && !esc1.candidate_visible, "Single-press Esc must clear live Cantonese composition");

        // Issue #18: Numpad digit (`MOD_NUMLOCK`) selects candidates when the live Cantonese
        // candidate panel is visible (`cand_sel_keys` contains digits), while Numpad `+`/`-`
        // flip pages; after `cancel_candidates()`, Numpad inserts literal digits inline.
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let np_pg_next = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert!(np_pg_next.candidate_visible && np_pg_next.current_page == 1, "Numpad '+' must advance page");
        let np_pg_prev = sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        assert!(np_pg_prev.candidate_visible && np_pg_prev.current_page == 0, "Numpad '-' must return to page 0");
        let np1 = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert_eq!(np1.committed_text, "食", "Numpad 1 with live panel open must select candidate #1");
        assert!(!np1.candidate_visible);
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.cancel_candidates(&mut rt);
        let np1_inline = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert!(np1_inline.committed_text.is_empty() && np1_inline.composing_text.ends_with('1'), "Numpad 1 after cancel_candidates must insert literal '1', got {:?}", np1_inline.composing_text);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2. Single-press Backspace edits directly during live typing
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let bs = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert_eq!(bs.composing_text, "si");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Multi-page `sik` (11 items -> 2 pages under default 10-key `1234567890`), `-`/`=` paging, and direct `0` selection
        let mut s_sik = StepSnapshot::default();
        for b in b"sik" {
            s_sik = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            s_sik.candidate_visible
                && s_sik.page_count == 2
                && s_sik.candidates.len() == 10
                && s_sik.selection_keys[9] == '0'
                && s_sik.candidates[0] == "食"
                && s_sik.candidates[9] == "錫"
        );
        let p2 = sess.handle_ov_key(&mut rt, b'=' as u32, 0, "");
        assert!(p2.candidate_visible && p2.current_page == 1 && p2.candidates[0] == "淅");
        let p1 = sess.handle_ov_key(&mut rt, b'-' as u32, 0, "");
        assert!(p1.candidate_visible && p1.current_page == 0 && p1.candidates[0] == "食");
        // Direct `'0'` selects the 10th candidate ("錫") immediately!
        let pick0 = sess.handle_ov_key(&mut rt, b'0' as u32, 0, "");
        assert_eq!(pick0.committed_text, "錫");
        assert!(!pick0.candidate_visible);

        // 4. Multi-word usage-frequency ranking persisted to SQLite WAL:
        //    Pick 識 3x, 惜 2x, 色 1x -> order must become [識, 惜, 色, 食, ...] across restart!
        let pick_word = |sess: &mut EngineSession, rt: &mut EngineRuntime, target: &str| {
            let mut snap = StepSnapshot::default();
            for b in b"sik" {
                snap = sess.handle_ov_key(rt, *b as u32, 0, "");
            }
            let pos = snap
                .candidates
                .iter()
                .position(|c| c == target)
                .unwrap_or_else(|| panic!("expected {target} in {:?}", snap.candidates));
            let digit = (b'1' + pos as u8) as u32;
            let commit = sess.handle_ov_key(rt, digit, 0, "");
            assert_eq!(commit.committed_text, target);
            assert!(!commit.candidate_visible);
        };
        for _ in 0..3 {
            pick_word(&mut sess, &mut rt, "識");
        }
        for _ in 0..2 {
            pick_word(&mut sess, &mut rt, "惜");
        }
        pick_word(&mut sess, &mut rt, "色");

        // Fresh EngineRuntime & EngineSession from disk (verifies immediate WAL persistence without deactivate)
        drop(sess);
        drop(rt);
        let mut rt2 = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("re-init rt2");
        let mut sess2 = EngineSession::new();
        sess2.activate(&mut rt2);
        let mut s_freq = StepSnapshot::default();
        for b in b"sik" {
            s_freq = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        assert_eq!(
            &s_freq.candidates[..5],
            &["識", "惜", "色", "錫", "食"],
            "True usage-frequency ranking must persist across restarts (3x 識 > 2x 惜 > 1x newer 色 > 1x older 錫 > static 食)"
        );
        // Default Space behavior (`UseSpaceAsFirstCandidateSelectionKey = false`, Cantonese multi-page):
        // Space advances to next candidate page (0 -> 1 -> 0); Esc hides panel, Space re-opens it; Enter commits #1 (`識`).
        let space_p2 = sess2.handle_ov_key(&mut rt2, KEY_SPACE, 0, "");
        assert!(
            space_p2.candidate_visible && space_p2.current_page == 1 && space_p2.committed_text.is_empty(),
            "Default SmartCantonese Space must flip to page 2 without committing, got {:?}",
            space_p2
        );
        let space_p1 = sess2.handle_ov_key(&mut rt2, KEY_SPACE, 0, "");
        assert!(
            space_p1.candidate_visible && space_p1.current_page == 0 && space_p1.candidates[0] == "識",
            "Second Space must wrap back to page 1 with 識 highlighted"
        );
        let esc_hide = sess2.handle_ov_key(&mut rt2, KEY_ESC, 0, "");
        assert!(!esc_hide.candidate_visible && !esc_hide.composing_text.is_empty());
        let space_reopen = sess2.handle_ov_key(&mut rt2, KEY_SPACE, 0, "");
        assert!(
            space_reopen.candidate_visible && space_reopen.committed_text.is_empty(),
            "Space after Esc in default next-page mode must re-open candidate panel instead of committing"
        );
        let enter_commit = sess2.handle_ov_key(&mut rt2, KEY_RETURN, 0, "");
        assert_eq!(enter_commit.committed_text, "識");

        // Opt-in SendCandidate mode (`UseSpaceAsFirstCandidateSelectionKey = true`):
        // Space commits the highlighted #1 candidate (`識`) immediately.
        let canto_plist_path = user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist");
        fs::write(
            &canto_plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string></dict></plist>",
        )
        .unwrap();
        rt2.check_and_reload_config_if_needed(true, false);
        for b in b"sik" {
            sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        let space_commit = sess2.handle_ov_key(&mut rt2, KEY_SPACE, 0, "");
        assert!(
            space_commit.committed_text == "識" && !space_commit.candidate_visible,
            "Opt-in UseSpaceAsFirstCandidateSelectionKey=true must commit highlighted #1 candidate (識), got {:?}",
            space_commit
        );
        let _ = fs::remove_file(&canto_plist_path);
        rt2.check_and_reload_config_if_needed(true, false);

        // 5. Progressive left-to-right multi-syllable selection (`sikfaan` -> `識` -> `番` -> auto-commit `識番`)
        let mut s_sf = StepSnapshot::default();
        for b in b"sikfaan" {
            s_sf = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        assert_eq!(s_sf.candidates[0], "食飯", "Full phrase must lead sikfaan candidates");
        assert_eq!(s_sf.candidates[1], "識", "Most-used single char 識 must follow 食飯");
        let after_first = sess2.handle_ov_key(&mut rt2, b'2' as u32, 0, "");
        assert!(after_first.committed_text.is_empty(), "Partial pin must not auto-commit yet");
        assert!(after_first.candidate_visible, "Live candidates must immediately advance to unpinned `faan`");
        assert!(after_first.candidates.contains(&"番".to_string()));
        let faan_pos = after_first.candidates.iter().position(|c| c == "番").unwrap();
        let after_second = sess2.handle_ov_key(&mut rt2, (b'1' + faan_pos as u8) as u32, 0, "");
        assert_eq!(after_second.committed_text, "識番", "Pinning final syllable must auto-commit 識番");
        assert!(!after_second.candidate_visible);

        // 6. Non-numeric Rime/TypeDuck tone letters (`yatv` -> 一, `yatqq` -> 日, `sikv` -> 色/識, `sikqq` -> 食)
        for (input, expected) in [("yatv", "一"), ("yatqq", "日"), ("sikqq", "食")] {
            let mut st = StepSnapshot::default();
            for b in input.as_bytes() {
                st = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
            }
            assert_eq!(st.candidates[0], expected, "Tone-letter input '{input}' must filter to '{expected}', got {:?}", st.candidates);
            let cm = sess2.handle_ov_key(&mut rt2, KEY_RETURN, 0, "");
            assert_eq!(cm.committed_text, expected);
        }

        // 7. Inline literal/punctuation clause completion under default settings (zero deadlock):
        //    `sik` + `,` + `faan` + `1` -> commits `識，飯` (or `食，飯`) immediately;
        //    `sik` + Shift+A + `faan` + `1` -> commits `...A飯` immediately.
        {
            for b in b"sik" {
                sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
            }
            sess2.handle_ov_key(&mut rt2, b',' as u32, 0, "");
            let mut s_clause = StepSnapshot::default();
            for b in b"faan" {
                s_clause = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
            }
            assert!(s_clause.candidate_visible && !s_clause.candidates.is_empty());
            let faan_idx = s_clause.candidates.iter().position(|c| c == "飯").unwrap();
            let cm_comma = sess2.handle_ov_key(&mut rt2, (b'1' + faan_idx as u8) as u32, 0, "");
            assert!(
                cm_comma.committed_text.ends_with("，飯") && !cm_comma.candidate_visible && cm_comma.composing_text.is_empty(),
                "Selecting final candidate after inline comma must auto-commit without looping, got committed={:?} composing={:?}",
                cm_comma.committed_text,
                cm_comma.composing_text
            );

            for b in b"sik" {
                sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
            }
            sess2.handle_ov_key(&mut rt2, b'A' as u32, MOD_SHIFT, "");
            let mut s_alpha_lit = StepSnapshot::default();
            for b in b"faan" {
                s_alpha_lit = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
            }
            let faan_idx2 = s_alpha_lit.candidates.iter().position(|c| c == "飯").unwrap();
            let cm_lit = sess2.handle_ov_key(&mut rt2, (b'1' + faan_idx2 as u8) as u32, 0, "");
            assert!(
                cm_lit.committed_text.ends_with("A飯") && !cm_lit.candidate_visible && cm_lit.composing_text.is_empty(),
                "Selecting final candidate after Shift+Letter literal must auto-commit without looping, got {:?}",
                cm_lit.committed_text
            );
        }

        // 8. MoveCursorAfterSelection=true progressive selection (`sikfaan` -> `識` -> `飯` -> auto-commits `識飯`)
        //    and alphabetic CandidateSelectionKeys live badge masking (`·` unfocused -> `a..i` focused).
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>MoveCursorAfterSelection</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt2.check_and_reload_config_if_needed(true, false);
        let mut s_mv = StepSnapshot::default();
        for b in b"sikfaan" {
            s_mv = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        let sik_idx = s_mv.candidates.iter().position(|c| c == "識").unwrap();
        let after_mv1 = sess2.handle_ov_key(&mut rt2, (b'1' + sik_idx as u8) as u32, 0, "");
        assert!(after_mv1.committed_text.is_empty() && after_mv1.candidate_visible);
        let faan_mv_idx = after_mv1.candidates.iter().position(|c| c == "飯").unwrap();
        let after_mv2 = sess2.handle_ov_key(&mut rt2, (b'1' + faan_mv_idx as u8) as u32, 0, "");
        assert_eq!(
            after_mv2.committed_text, "識飯",
            "MoveCursorAfterSelection=true must auto-commit when progressive selection finishes"
        );
        assert!(!after_mv2.candidate_visible && after_mv2.composing_text.is_empty());

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CandidateSelectionKeys</key><string>asdfghjkl</string></dict></plist>\n",
        )
        .unwrap();
        rt2.check_and_reload_config_if_needed(true, false);
        let mut s_alpha_keys = StepSnapshot::default();
        for b in b"sik" {
            s_alpha_keys = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        assert!(
            s_alpha_keys.selection_keys.iter().all(|&k| k == '\u{00B7}'),
            "Alphabetic selection keys must mask with '·' while unfocused in live Cantonese mode, got {:?}",
            s_alpha_keys.selection_keys
        );
        let s_alpha_focused = sess2.handle_ov_key(&mut rt2, KEY_DOWN, 0, "");
        assert_eq!(
            s_alpha_focused.selection_keys.first().copied(),
            Some('a'),
            "Focusing Cantonese candidate panel must restore alphabetic selection keys"
        );
        // First Esc closes focused panel while preserving preedit; second Esc clears preedit.
        sess2.handle_ov_key(&mut rt2, KEY_ESC, 0, "");
        sess2.handle_ov_key(&mut rt2, KEY_ESC, 0, "");

        // 9. Opt-in AllowNumericToneInput=true restores numeric tone digits (`yat6` -> 日)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>AllowNumericToneInput</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt2.check_and_reload_config_if_needed(true, false);
        let mut s_num = StepSnapshot::default();
        for b in b"yat6" {
            s_num = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        assert_eq!(s_num.candidates[0], "日");
        let cm_num = sess2.handle_ov_key(&mut rt2, KEY_RETURN, 0, "");
        assert_eq!(cm_num.committed_text, "日");

        // 10. Opt-in UseSpaceAsFirstCandidateSelectionKey=true restores Space-sends-first-candidate
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt2.check_and_reload_config_if_needed(true, false);
        let mut s_send = StepSnapshot::default();
        for b in b"sik" {
            s_send = sess2.handle_ov_key(&mut rt2, *b as u32, 0, "");
        }
        assert!(s_send.candidate_visible && s_send.candidates[0] == "識");
        let cm_space_send = sess2.handle_ov_key(&mut rt2, KEY_SPACE, 0, "");
        assert_eq!(
            cm_space_send.committed_text, "識",
            "UseSpaceAsFirstCandidateSelectionKey=true must commit highlighted candidate on Space"
        );

        drop(sess2);
        drop(rt2);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_core_keykey_parity_defaults_frequency_override_and_symbols() {
        let root = std::env::temp_dir().join(format!(
            "keykey_rust_core_parity_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let cj_table = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5HK\n%tcname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nb 月\n%keyname end\n%chardef begin\na 日\na 𨋢\nab 明\n%chardef end\n",
        )
        .unwrap();
        let mixed_punct = CinTable::parse_str(
            "Punctuations-cj-mixedwidth-cin",
            "%gen_inp\n%ename MixedPunct\n%keyname begin\n%keyname end\n%chardef begin\n, ，\n. 。\n; ;\n? ?\n< <\n< ,\n%chardef end\n",
        )
        .unwrap();
        let canned_xml = r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>CannedMessages</key><array>
  <dict>
    <key>Name</key><dict><key>en</key><string>Commmon</string><key>zh_TW</key><string>常用符號</string></dict>
    <key>IsSymbolButtonList</key><string>true</string>
    <key>Messages</key><array><string>，</string><string>。</string></array>
  </dict>
  <dict>
    <key>Name</key><dict><key>en</key><string>Emoji (Emoticons)</string><key>zh_TW</key><string>表情符號</string></dict>
    <key>IsSymbolButtonList</key><string>false</string>
    <key>Messages</key><array>
      <dict><key>Name</key><string>Happy Smile</string><key>Text</key><string>:-)</string></dict>
    </array>
  </dict>
</array></dict></plist>"#
            .to_string();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.1.0-core-parity".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj_table, mixed_punct],
            assoc: BTreeMap::new(),
            canned_messages_xml: canned_xml,
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let user_dir = root.join("user");
        let gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&gen_dir).unwrap();

        // Omitted `%selkey` and omitted `%auto_compose` -> must default to 10 keys (`1..9, 0`) & live ComposeWhileTyping=true!
        let hk_cin = "\
%gen_inp
%ename HK
%cname HK
%keyname begin
g g
o o
%keyname end
%chardef begin
go 高
go 告
go 稿
go 膏
go 糕
go 縞
go 槁
go 羔
go 咎
go 鎬
go 哥
%chardef end
";
        fs::write(gen_dir.join("HK.cin"), hk_cin).unwrap();
        fs::write(
            user_dir.join("UserCannedMessages.txt"),
            "Greeting\t多謝晒！\nStandalone snippet\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init parity rt");

        // 1. OneKey disabled by default (`""`): backtick & tilde do NOT open OneKey!
        assert_eq!(rt.appearance_settings().one_key_trigger, "");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        let no_ok = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        assert!(!no_ok.candidate_visible && no_ok.composing_text.is_empty());

        // 2. Deduplicated symbol categories (no duplicate 常用標點), Emoji (label, value) preserved, UserCannedMessages.txt merged into 用戶自訂
        let cats = rt.symbol_categories();
        assert_eq!(cats[0].name, "常用符號", "Must not prepend duplicate 常用標點 when 常用符號 is present");
        let emoji = cats.iter().find(|c| c.name == "表情符號").expect("emoji cat");
        assert_eq!(emoji.labels[0], "Happy Smile");
        assert_eq!(emoji.items[0], ":-)");
        let user_def = cats.iter().find(|c| c.name == "用戶自訂").expect("user defined cat");
        assert_eq!(user_def.labels, vec!["Greeting", "Standalone snippet"]);
        assert_eq!(user_def.items, vec!["多謝晒！", "Standalone snippet"]);

        // 3. Custom HK.cin (omitted `%auto_compose`): defaults to ComposeWhileTyping=false (OVIMGeneric.cpp:715),
        //    10 keys (1..9, 0), reading_range_utf16 set, and accumulated use_count ranking; `%auto_compose true` opts in!
        let hk_auto_cin = hk_cin.replace("%cname HK\n", "%cname HKAuto\n%auto_compose true\n");
        fs::write(gen_dir.join("HKAuto.cin"), &hk_auto_cin).unwrap();
        rt.check_and_reload_config_if_needed(true, false);

        assert!(rt.set_primary_input_method("Generic-HK-cin"));
        sess.handle_ov_key(&mut rt, b'g' as u32, 0, "");
        let s_go_buf = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        assert!(!s_go_buf.candidate_visible, "Custom HK.cin without %auto_compose must default to ComposeWhileTyping=false");
        assert_eq!(s_go_buf.composing_text, "go");
        assert_eq!(s_go_buf.reading_range_utf16, (0, 2));
        let s_go = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(s_go.candidate_visible, "Space opens candidate list for custom HK.cin with duplicates");
        assert_eq!(s_go.composing_text, "go");
        assert_eq!(s_go.reading_range_utf16, (0, 2));
        assert_eq!(s_go.candidates.len(), 10);
        assert_eq!(s_go.selection_keys[9], '0');
        assert_eq!(s_go.candidates[9], "鎬");
        assert_eq!(s_go.page_count, 2);

        // Press '0' to pick 10th candidate ("鎬")
        let p0 = sess.handle_ov_key(&mut rt, b'0' as u32, 0, "");
        assert_eq!(p0.committed_text, "鎬");

        // Pick "稿" 3 times, then pick "告" 1 time -> "稿" (use_count=3) MUST stay ahead of "告" (use_count=1)!
        for _ in 0..3 {
            sess.handle_ov_key(&mut rt, b'g' as u32, 0, "");
            sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
            let st = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            let pos = st.candidates.iter().position(|c| c == "稿").unwrap();
            let key = st.selection_keys[pos] as u32;
            let cm = sess.handle_ov_key(&mut rt, key, 0, "");
            assert_eq!(cm.committed_text, "稿");
        }
        sess.handle_ov_key(&mut rt, b'g' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        let st_before_gou = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        let gou_pos = st_before_gou.candidates.iter().position(|c| c == "告").unwrap();
        let cm_gou = sess.handle_ov_key(&mut rt, st_before_gou.selection_keys[gou_pos] as u32, 0, "");
        assert_eq!(cm_gou.committed_text, "告");

        sess.handle_ov_key(&mut rt, b'g' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        let st_ranked = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(st_ranked.candidates[0], "稿", "3x 稿 must outrank 1x more-recent 告 by accumulated use_count");
        assert_eq!(st_ranked.candidates[1], "告", "1x more-recent 告 must outrank 1x older 鎬 by recency tie-break");
        assert_eq!(st_ranked.candidates[2], "鎬");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        assert!(rt.set_primary_input_method("Generic-HKAuto-cin"));
        sess.handle_ov_key(&mut rt, b'g' as u32, 0, "");
        let s_auto = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        assert!(s_auto.candidate_visible, "Custom HKAuto.cin with %auto_compose true must auto-compose live");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        assert!(rt.set_primary_input_method("Generic-HK-cin"));

        // 4. Cangjie UseOverrideTable (`Punctuations-cj-mixedwidth-cin`) + BIG-5 CP950 filter (`𨋢` hidden, `日` kept)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj5-hk-cin.plist"),
            r#"<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
  <key>UseOverrideTable</key><string>Punctuations-cj-mixedwidth-cin</string>
  <key>UseCharactersSupportedByEncoding</key><string>BIG-5</string>
</dict></plist>"#,
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(rt.set_primary_input_method("Generic-cj5-hk-cin"));
        sess.deactivate(&mut rt);
        sess.activate(&mut rt);
        let ov_comma = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        assert_eq!(ov_comma.committed_text, "，");
        let ov_semi = sess.handle_ov_key(&mut rt, b';' as u32, 0, "");
        assert_eq!(ov_semi.committed_text, ";", "Mixed-width override table must emit half-width ';'");
        // Typing 'a' + Space under BIG-5 filter must filter out non-Big5 Plane-2 `𨋢` and commit sole remaining `日`!
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let big5_only = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(big5_only.committed_text, "日");

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_live_generic_digit_radical_extension_beats_selkey() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_digit_rad_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(user_dir.join("DataTables").join("Generic")).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.1.0-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("DataTables").join("Generic").join("DigitRad.cin"),
            "%gen_inp\n%ename DigitRad\n%cname 數字碼\n%auto_compose true\n%keyname begin\na a\n0 0\n%keyname end\n%chardef begin\na 甲\na0 乙\n%chardef end\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-DigitRad-cin</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // Typing 'a' opens live panel (`甲`); typing '0' extends reading to `a0` (`乙`), Space commits `乙`.
        let st_a = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(st_a.candidate_visible && st_a.candidates == vec!["甲"]);
        let st_a0 = sess.handle_ov_key(&mut rt, b'0' as u32, 0, "");
        assert!(!st_a0.beep, "Digit radical '0' extending 'a' -> 'a0' must not beep as out-of-range selkey");
        assert!(st_a0.candidate_visible && st_a0.candidates == vec!["乙"]);
        let cm_eth = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(cm_eth.committed_text, "乙");

        // Pressing '1' (not a prefix extension) still selects candidate 1 (`甲`) directly.
        let st_a2 = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(st_a2.candidate_visible);
        let cm_jia = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(cm_jia.committed_text, "甲");

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_cangjie3_head_star_tail_wildcard_uses_paired_quick_and_commonness() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_cj3_wc_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let cj3 = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie 3\n%cname 倉頡三代\n%endkey ?*#\n%keyname begin\no 人\nf 火\nn 弓\nh 竹\nv 女\na 日\n? ？\n* ＊\n# ＃\n%keyname end\n%chardef begin\n? ？\n* ＊\n* †\n* §\n# ＃\noaaf 罕\nof 伙\nonf 你\nohvf 係\nogf 焦\n%chardef end\n",
        )
        .unwrap();
        let quick3 = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename Quick 3\n%cname 速成三代\n%keyname begin\no 人\nf 火\n%keyname end\n%chardef begin\nof 伙\nof 你\nof 係\nof 焦\n%chardef end\n",
        )
        .unwrap();
        let mut unigrams = BTreeMap::new();
        unigrams.insert("@CR:焦".to_string(), vec![("ziu1".to_string(), -2.0f32, 0.0f32)]);
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.3.1-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj3, quick3],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-cj-cin</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // `o*f` + Space must prioritize paired Quick 3 (`of`) order: 伙, 你, 係, 焦 before rare 罕 (`oaaf`).
        for b in b"o*f" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let st = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(st.candidate_visible);
        assert_eq!(
            &st.candidates[..4],
            &["伙", "你", "係", "焦"],
            "Cangjie 3 `o*f` wildcard must prioritize paired Quick 3 (`of`) order ahead of rare `oaaf`, got {:?}",
            st.candidates
        );
        assert_eq!(st.candidates[4], "罕");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Exact single-char punctuation keys `?`, `*`, `#` must NOT expand as wildcards in Cangjie 3.
        let qm = sess.handle_ov_key(&mut rt, b'?' as u32, 0, "");
        assert_eq!(qm.committed_text, "？", "Idle `?` in Cangjie 3 must commit ？ rather than wildcard-expanding");
        let star = sess.handle_ov_key(&mut rt, b'*' as u32, 0, "");
        assert!(
            star.candidate_visible && star.candidates == vec!["＊", "§"],
            "Idle `*` in Cangjie 3 (default BIG5-HKSCS) must present [＊, §] rather than scanning all entries, got {:?}",
            star.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        let hash = sess.handle_ov_key(&mut rt, b'#' as u32, 0, "");
        assert_eq!(hash.committed_text, "＃", "Idle `#` in Cangjie 3 must commit ＃");

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_cantonese_space_pages_despite_legacy_show_with_space_and_mid_cursor() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_canto_space_v231_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams = BTreeMap::new();
        let mut sik_entries = Vec::new();
        for (i, ch) in [
            "食", "識", "色", "式", "適", "息", "釋", "飾", "惜", "悉", "析", "昔", "熄", "錫",
            "拭", "軾", "嗇", "瘜", "皙", "奭",
        ]
        .iter()
        .enumerate()
        {
            sik_entries.push((ch.to_string(), -1.0f32 - (i as f32) * 0.1, 0.0f32));
        }
        unigrams.insert("@C:sik".to_string(), sik_entries);
        let faan_entries: Vec<(String, f32, f32)> = [
            "飯", "番", "反", "返", "煩", "範", "販", "犯", "凡", "帆", "繁", "翻",
        ]
        .iter()
        .enumerate()
        .map(|(i, ch)| (ch.to_string(), -1.0f32 - (i as f32) * 0.1, 0.0f32))
        .collect();
        unigrams.insert("@C:faan".to_string(), faan_entries);

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.3.1-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string></dict></plist>",
        )
        .unwrap();
        // Legacy plist with ShowCandidateListWithSpace=true and explicit UseSpaceAsFirstCandidateSelectionKey=false
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string><key>ShowCandidateListWithSpace</key><string>true</string><key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let mut st = sess.handle_ov_key(&mut rt, b's' as u32, 0, "");
        for b in b"ik" {
            st = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(st.candidate_visible && st.page_count >= 2 && st.current_page == 0);
        let p1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(
            p1.committed_text.is_empty() && p1.candidate_visible && p1.current_page == 1,
            "First Space must flip page 0 -> 1 even when legacy ShowCandidateListWithSpace=true exists, got committed='{}' page={}/{}",
            p1.committed_text,
            p1.current_page,
            p1.page_count
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Mid-sentence cursor (`sikfaan` + Left -> cursor before end) must ALSO flip page 0 -> 1 on first Space
        for b in b"sikfaan" {
            st = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(st.composing_text.chars().count() >= 2);
        let left = sess.handle_ov_key(&mut rt, KEY_LEFT, 0, "");
        assert!(left.candidate_visible && left.current_page == 0 && left.page_count >= 2);
        let mid_space = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(
            mid_space.committed_text.is_empty() && mid_space.candidate_visible && mid_space.current_page == 1,
            "Mid-cursor Space in next-page mode must advance immediately to page 1, got committed='{}' page={}/{}",
            mid_space.committed_text,
            mid_space.current_page,
            mid_space.page_count
        );

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_generic_cin_leading_space_selkey_and_multipage_live_compose_space_paging() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_cin_space_v231_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(user_dir.join("DataTables").join("Generic")).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.3.1-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let cands = [
            "食", "識", "色", "式", "適", "息", "釋", "飾", "惜", "悉", "析", "昔", "熄", "錫",
            "拭", "軾", "嗇", "瘜", "皙", "奭", "餝", "穡",
        ];
        let mut cin_txt = String::from(
            "%gen_inp\n%ename HKTest\n%cname 香港粵語測試\n%selkey \" 123456789\"\n%keyname begin\ns s\ni i\nk k\n1 1\n%keyname end\n%chardef begin\n",
        );
        for ch in &cands {
            cin_txt.push_str(&format!("sik {}\n", ch));
        }
        // Add a prefix extension `sik1` so we also verify locking live_compose on page 1 lets '1' pick page 1's candidate!
        cin_txt.push_str("sik1 錯\n%chardef end\n");
        fs::write(user_dir.join("DataTables").join("Generic").join("HKTest.cin"), &cin_txt).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-HKTest-cin</string></dict></plist>",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-HKTest-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><string>true</string><key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let mut st = sess.handle_ov_key(&mut rt, b's' as u32, 0, "");
        for b in b"ik" {
            st = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(st.candidate_visible && st.current_page == 0 && st.page_count >= 3);
        assert!(
            !st.selection_keys.contains(&' '),
            "generic_selection_keys must strip leading space from %selkey when UseSpaceAsFirstCandidateSelectionKey=false, got {:?}",
            st.selection_keys
        );

        let p1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(
            p1.committed_text.is_empty() && p1.candidate_visible && p1.current_page == 1 && p1.candidate_in_control,
            "Space in custom .cin with leading-space %selkey and UseSpaceAsFirstCandidateSelectionKey=false must page 0 -> 1 and lock live_compose, got committed='{}' page={} in_control={}",
            p1.committed_text,
            p1.current_page,
            p1.candidate_in_control
        );

        let picked = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(
            picked.committed_text, cands[9],
            "Pressing '1' on page 1 after Space paging must commit page 1's first candidate ({}), not extend prefix sik1",
            cands[9]
        );

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_lazy_cin_symbol_and_readonly_user_db_on_startup() {
        let root = std::env::temp_dir().join(format!("kk_lazy_startup_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let cj5 = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%ename Cangjie5\n%tcname 倉頡5代\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        )
        .unwrap();
        let q5 = CinTable::parse_str(
            "Generic-simplex5-hk-cin",
            "%ename Quick5\n%tcname 速成5代\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        )
        .unwrap();
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.3.1-lazy".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj5, q5],
            canned_messages_xml: "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>CannedMessages</key><array><dict><key>Name</key><dict><key>en</key><string>Common</string><key>zh_TW</key><string>常用符號</string></dict><key>IsSymbolButtonList</key><string>true</string><key>Messages</key><array><string>，</string></array></dict></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("initialize ok");

        // 1. Neither SmartMandarinUserData.db nor UserData.db should be created on idle startup.
        assert!(
            !user_dir
                .join("OVIMMandarinPackage")
                .join("SmartMandarinUserData.db")
                .exists(),
            "idle startup must not create SmartMandarinUserData.db"
        );
        assert!(
            !user_dir.join("UserData.db").exists(),
            "idle startup must not open or create UserData.db before symbol_categories() is requested"
        );

        // 2. Listing available IMs & localized primary name must decode ZERO .cin %chardef tables.
        let ims = rt.available_input_methods();
        assert!(ims.iter().any(|i| i.identifier == "Generic-cj5-hk-cin" && i.localized_name == "倉頡5代"));
        assert!(ims.iter().any(|i| i.identifier == "Generic-simplex5-hk-cin" && i.localized_name == "速成5代"));
        let _ = rt.primary_input_method_localized_name();
        assert_eq!(
            rt.lexicon.decoded_system_cin_count(),
            0,
            "SmartCantonese startup + available_input_methods must decode 0 system .cin tables"
        );

        // 3. Requesting symbol_categories() lazily parses XML & returns categories.
        let cats = rt.symbol_categories();
        assert!(cats.iter().any(|c| c.name == "常用符號"));

        // 4. Switching to Generic-cj5-hk-cin and typing decodes ONLY that single .cin table (1 of 2).
        assert!(rt.set_primary_input_method("Generic-cj5-hk-cin"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        let st = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(st.handled);
        assert_eq!(
            rt.lexicon.decoded_system_cin_count(),
            1,
            "Typing in Generic-cj5-hk-cin must lazily decode only 1 of 2 system .cin tables"
        );

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_wave2a_mru_before_truncate_space_stability_wildcard_cap_and_cin_precedence() {
        let root = std::env::temp_dir().join(format!("kk_wave2a_engine_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        // Intentionally name `z_data` > `a_user` lexicographically to prove `user_dir` overrides
        // `data_dir` regardless of alphabetical path / drive-letter order (`A-13#3`).
        let data_dir = root.join("z_data");
        let user_dir = root.join("a_user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(data_dir.join("DataTables").join("Generic")).unwrap();
        fs::create_dir_all(user_dir.join("DataTables").join("Generic")).unwrap();

        let mut unigrams = BTreeMap::new();
        unigrams.insert(
            "@C:sik".to_string(),
            vec![("食".to_string(), -1.5, 0.0), ("識".to_string(), -2.0, 0.0)],
        );
        unigrams.insert(
            "@C:faan".to_string(),
            vec![("飯".to_string(), -1.5, 0.0), ("返".to_string(), -2.0, 0.0)],
        );
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.3.1-wave2a".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        // Shared `data_dir` table defines `ab -> 舊` while `user_dir` overrides `ab -> 壹..柒` (7 entries).
        fs::write(
            data_dir.join("DataTables").join("Generic").join("Overlap.cin"),
            "%gen_inp\n%ename Overlap\n%cname 舊版\n%selkey 123456789\n%keyname begin\na a\nb b\n%keyname end\n%chardef begin\nab 舊\n%chardef end\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("DataTables").join("Generic").join("Overlap.cin"),
            "%gen_inp\n%ename Overlap\n%cname 用戶版\n%selkey 123456789\n%max_keystroke 3\n%keyname begin\na a\nb b\n%keyname end\n%chardef begin\nab 壹\nab 貳\nab 參\nab 肆\nab 伍\nab 陸\nab 柒\n%chardef end\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-Overlap-cin</string></dict></plist>",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-Overlap-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><string>false</string><key>UseDynamicFrequency</key><string>true</string><key>SendFirstCandidateWithSpaceWithOnePageList</key><string>false</string><key>MatchZeroOrMoreChar</key><string>*</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. A-13#3: `a_user` (`用戶版`) must override `z_data` (`舊版`).
        assert_eq!(rt.primary_input_method_localized_name(), "用戶版");

        // 2. A-11: On a single-page locked Generic panel (`pc == 1`), moving highlight to index 5 (`陸`)
        //    and pressing Space must NOT reset `cand_highlight` back to 0.
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        let open = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(open.candidate_visible && open.page_count == 1 && open.candidates.len() == 7);
        for _ in 0..5 {
            sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        }
        let after_space = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(
            after_space.highlighted_candidate_index, 5,
            "Space on a 1-page locked Generic panel must preserve cand_highlight instead of resetting to 0"
        );
        // Commit index 5 (`陸`, static index >= 4) so MRU promotes `陸` to #1!
        let cm_lu = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(cm_lu.committed_text, "陸");

        // 3. A-06: Type `ab` then `,` (punctuation auto-commit uses `limit = 4`): must commit MRU #1 `陸` + `，`
        //    even though `陸` sat at static index 5 >= 4!
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        let auto_punct = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        assert_eq!(
            auto_punct.committed_text, "陸，",
            "Punctuation auto-commit (limit=4) must promote MRU #1 candidate from static index >= 4 before truncating"
        );

        // 4. A-13#2: Wildcard buffer is capped at `max_radical_length + 2` (3 + 2 = 5); 6th `*` must beep!
        for _ in 0..5 {
            let step = sess.handle_ov_key(&mut rt, b'*' as u32, 0, "");
            assert!(!step.beep);
        }
        let overflow_wc = sess.handle_ov_key(&mut rt, b'*' as u32, 0, "");
        assert!(overflow_wc.beep, "Wildcard radical buffer must cap growth and beep past max_radical_length + 2");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 5. A-11: SmartCantonese `UseSpaceAsFirstCandidateSelectionKey=true` + `ShowCandidateListWithSpace=true`
        //    focuses the live panel on first Space and commits #1 on second Space.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string><key>ShowCandidateListWithSpace</key><string>true</string></dict></plist>",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(rt.set_primary_input_method("SmartCantonese"));
        sess.deactivate(&mut rt);
        sess.activate(&mut rt);
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sp1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(
            sp1.committed_text.is_empty() && sp1.candidate_visible && sp1.candidate_in_control,
            "First Space with ShowCandidateListWithSpace=true must focus live Cantonese panel"
        );
        let sp2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(sp2.committed_text, "食", "Second Space must commit highlighted Cantonese candidate");

        // 6. B-19: `highlight_candidate_at_global_index` updates page & highlight without committing,
        //    and a single `select_candidate_at_page_index` commits only the selected syllable once
        //    on multi-syllable SmartCantonese (`sikfaan`).
        for b in b"sikfaan" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let pre_hl = sess.snapshot(&rt, true);
        assert!(pre_hl.candidate_visible && pre_hl.all_candidates.len() >= 2);
        let expected_first = pre_hl.all_candidates[1].clone();
        let hl_step = sess.highlight_candidate_at_global_index(&mut rt, 1);
        assert!(
            hl_step.handled
                && hl_step.committed_text.is_empty()
                && hl_step.candidate_visible
                && hl_step.candidate_in_control
                && hl_step.current_page == 0
                && hl_step.highlighted_candidate_index == 1,
            "highlight_candidate_at_global_index(1) must move highlight without committing"
        );
        let fin1 = sess.select_candidate_at_page_index(&mut rt, hl_step.highlighted_candidate_index);
        assert!(
            fin1.handled && fin1.committed_text.is_empty() && fin1.candidate_visible,
            "First Finalize on multi-syllable SmartCantonese must pin syllable 1 and advance to syllable 2 (not double-commit)"
        );
        assert!(
            fin1.composing_text.starts_with(&expected_first),
            "Pinned syllable 1 ({}) must appear at start of composing_text ({})",
            expected_first,
            fin1.composing_text
        );
        let fin2 = sess.select_candidate_at_page_index(&mut rt, fin1.highlighted_candidate_index);
        assert!(
            fin2.handled && !fin2.candidate_visible && fin2.committed_text.starts_with(&expected_first),
            "Second Finalize must commit full 2-syllable SmartCantonese phrase cleanly"
        );

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_relaxhk_cin_bundle_lazy_variants_and_idle_digits() {
        const RELAXHK_RAW: &str = include_str!("../../DataTables/Relaxhk.cin");
        let mut relaxhk = CinTable::parse_str("Generic-Relaxhk-cin", RELAXHK_RAW)
            .expect("parse bundled Relaxhk.cin");
        assert_eq!(relaxhk.cname, "鬆馳耶魯", "Bundled Relaxhk.cin %cname must be 鬆馳耶魯");
        relaxhk.ename = "RelaxHK".to_string();
        relaxhk.cname = "鬆馳耶魯".to_string();
        relaxhk.tcname = "鬆馳耶魯".to_string();
        relaxhk.scname = "松驰耶鲁".to_string();

        let pair_count: usize = relaxhk.entries.values().map(|v| v.len()).sum();
        assert_eq!(pair_count, 11_671, "Bundled Relaxhk.cin must preserve all 11,671 %chardef pairs");
        assert_eq!(relaxhk.lookup_exact("ngo").first().map(|s| s.as_str()), Some("我"));
        assert_eq!(relaxhk.lookup_exact("an").first().map(|s| s.as_str()), Some("銀"));
        assert_eq!(relaxhk.lookup_exact("oi").first().map(|s| s.as_str()), Some("外"));
        assert_eq!(relaxhk.lookup_exact("bui").first().map(|s| s.as_str()), Some("背"));
        assert_eq!(relaxhk.lookup_exact("booi").first().map(|s| s.as_str()), Some("背"));
        assert_eq!(relaxhk.lookup_exact("chui").first().map(|s| s.as_str()), Some("取"));
        assert_eq!(relaxhk.lookup_exact("tsui").first().map(|s| s.as_str()), Some("取"));

        let root = std::env::temp_dir().join(format!("kk_relaxhk_bundle_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.6-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![relaxhk],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string())
            .expect("init RelaxHK rt");
        assert_eq!(
            rt.lexicon.decoded_system_cin_count(),
            0,
            "available_input_methods must not decode Relaxhk.cin at startup"
        );
        let ims = rt.available_input_methods();
        assert_eq!(ims[1].identifier, "BlendedMixed");
        assert_eq!(ims[2].identifier, "Generic-Relaxhk-cin");
        assert_eq!(ims[2].localized_name, "鬆馳耶魯");
        assert_eq!(rt.lexicon.decoded_system_cin_count(), 0);

        assert!(rt.set_primary_input_method("Generic-Relaxhk-cin"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Idle digits `1`..`6` (declared in legacy `%keyname`/`%endkey`) must pass through untouched.
        for d in b'1'..=b'6' {
            let st = sess.handle_ov_key(&mut rt, d as u32, 0, "");
            assert!(
                !st.handled && !st.beep && st.composing_text.is_empty() && st.committed_text.is_empty(),
                "Idle digit '{}' must pass through to host app in RelaxHK",
                d as char
            );
        }

        // 2. Typing `ngo` + `1` commits `我` (preserving Keith's exact #1 candidate).
        for b in b"ngo" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let ngo_open = sess.snapshot(&rt, true);
        assert!(ngo_open.candidate_visible && ngo_open.candidates.first().map(|s| s.as_str()) == Some("我"));
        let ngo_commit = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(ngo_commit.committed_text, "我");

        // 3. Space paging on multi-page `sung` (`送`, `餸`, `鬆`, ...) + pick `3` (`鬆`) + MRU promotion.
        for b in b"sung" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sung_p0 = sess.snapshot(&rt, true);
        assert!(sung_p0.candidate_visible && sung_p0.page_count >= 2 && sung_p0.candidates[2] == "鬆");
        let sung_p1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(sung_p1.current_page, 1, "Space must advance RelaxHK candidate page by default");
        let sung_back = sess.handle_ov_key(&mut rt, KEY_PAGE_UP, 0, "");
        assert_eq!(sung_back.current_page, 0);
        let sung_pick = sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
        assert_eq!(sung_pick.committed_text, "鬆");

        // Next typing of `sung` promotes `鬆` to #1 via dynamic frequency (MRU).
        for b in b"sung" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sung_mru = sess.snapshot(&rt, true);
        assert_eq!(sung_mru.candidates.first().map(|s| s.as_str()), Some("鬆"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. Lazy-sound spelling variants (`an -> 銀`, `oi -> 外`, `booi`/`bui -> 背`, `chui`/`tsui -> 取`).
        for (keys, expected) in [
            ("an", "銀"),
            ("oi", "外"),
            ("booi", "背"),
            ("bui", "背"),
            ("chui", "取"),
            ("tsui", "取"),
        ] {
            for b in keys.as_bytes() {
                sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            }
            let c = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
            assert_eq!(c.committed_text, expected, "RelaxHK variant '{keys}' must produce '{expected}'");
        }

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_newyale_cin_bundle_rankings_and_lazy_decode() {
        const NEWYALE_RAW: &str = include_str!("../../DataTables/NewYale.cin");
        let mut newyale = CinTable::parse_str("Generic-NewYale-cin", NEWYALE_RAW)
            .expect("parse bundled NewYale.cin");
        newyale.ename = "NewYale".to_string();
        newyale.cname = "新耶魯".to_string();
        newyale.tcname = "新耶魯".to_string();
        newyale.scname = "新耶鲁".to_string();

        let pair_count: usize = newyale.entries.values().map(|v| v.len()).sum();
        assert_eq!(pair_count, 179_651, "Bundled NewYale.cin v1.0.0 must preserve all 179,651 %chardef pairs");
        assert!(newyale.lookup_exact("ho").iter().any(|s| s == "好"), "NewYale v1.0.0 'ho' must include 好");
        assert!(newyale.lookup_exact("shueng").iter().any(|s| s == "想"), "NewYale v1.0.0 'shueng' must include 想");
        assert!(newyale.lookup_exact("hom").iter().any(|s| s == "磡"), "NewYale v1.0.0 'hom' must include 磡");
        assert!(newyale.lookup_exact("dong").iter().any(|s| s == "東"), "NewYale v1.0.0 'dong' must include 東");

        // Ranking verification: colloquial 撐 on Page 1, bound morpheme 麼 ahead of 仫/耱,
        // HK standard 床/群 ahead of 牀/羣, unified ngo/or/ngoh/ngor/oh, and Jyutping demoted last on colliding j- keys.
        for key in ["caang", "chaang"] {
            let vals = newyale.lookup_exact(key);
            let idx = vals.iter().position(|s| s == "撐").expect("撐 in caang/chaang");
            assert!(idx < 10, "NewYale '{key}' must place 撐 on Page 1, got #{}", idx + 1);
        }
        let moh = newyale.lookup_exact("moh");
        let idx_moh = moh.iter().position(|s| s == "麼").expect("麼 in moh");
        let idx_mu = moh.iter().position(|s| s == "仫").expect("仫 in moh");
        let idx_mo6 = moh.iter().position(|s| s == "耱").expect("耱 in moh");
        assert!(idx_moh < 6 && idx_moh < idx_mu && idx_moh < idx_mo6);

        let cong = newyale.lookup_exact("cong");
        assert_eq!(cong.first().map(|s| s.as_str()), Some("床"));
        let idx_cong_old = cong.iter().position(|s| s == "牀").expect("牀 in cong");
        assert!(0 < idx_cong_old);

        let kwan = newyale.lookup_exact("kwan");
        let idx_kwan_gwaan = kwan.iter().position(|s| s == "關").expect("關 in kwan");
        let idx_kwan_grp = kwan.iter().position(|s| s == "群").expect("群 in kwan");
        let idx_kwan_old = kwan.iter().position(|s| s == "羣").expect("羣 in kwan");
        assert!(idx_kwan_gwaan < 10 && idx_kwan_grp < 10 && idx_kwan_grp < idx_kwan_old);

        for (key, non_jp, jp_char) in [
            ("jan", "真", "人"),
            ("jau", "走", "有"),
            ("jat", "質", "一"),
            ("jyu", "主", "魚"),
            ("joeng", "張", "楊"),
        ] {
            let vals = newyale.lookup_exact(key);
            let idx_non = vals.iter().position(|s| s == non_jp).expect("non-Jyutping char");
            let idx_jp = vals.iter().position(|s| s == jp_char).expect("Jyutping char");
            assert!(
                idx_non < 10 && idx_non < idx_jp,
                "NewYale '{key}' must rank non-Jyutping '{non_jp}' (#{}) on Page 1 strictly ahead of Jyutping '{jp_char}' (#{})",
                idx_non + 1,
                idx_jp + 1
            );
        }

        let ngo = newyale.lookup_exact("ngo");
        assert_eq!(ngo.first().map(|s| s.as_str()), Some("我"));
        for sibling in ["or", "ngoh", "ngor", "oh"] {
            assert_eq!(newyale.lookup_exact(sibling), ngo, "Unified equivalence group mismatch for '{sibling}'");
        }

        let root = std::env::temp_dir().join(format!("kk_newyale_bundle_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.11-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![newyale],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init NewYale rt");
        assert_eq!(
            rt.lexicon.decoded_system_cin_count(),
            0,
            "available_input_methods must not decode NewYale.cin at startup"
        );
        let ims = rt.available_input_methods();
        assert_eq!(ims[1].identifier, "BlendedMixed");
        assert_eq!(ims[2].identifier, "Generic-NewYale-cin");
        assert_eq!(ims[2].localized_name, "新耶魯（單字碼表）");
        assert!(
            ims[2].suppressed,
            "Generic-NewYale-cin must be suppressed by default when ModulesSuppressedFromUI is absent"
        );
        assert_eq!(rt.lexicon.decoded_system_cin_count(), 0);

        let cn_rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_CN".to_string()).unwrap();
        assert_eq!(cn_rt.available_input_methods()[2].localized_name, "新耶鲁（单字码表）");
        let en_rt = EngineRuntime::initialize(data_dir, user_dir, "en".to_string()).unwrap();
        assert_eq!(en_rt.available_input_methods()[2].localized_name, "NewYale (Single-Char Table)");

        assert!(rt.set_primary_input_method("Generic-NewYale-cin"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // Idle digits 0..9 pass through untouched.
        for d in b'0'..=b'9' {
            let st = sess.handle_ov_key(&mut rt, d as u32, 0, "");
            assert!(!st.handled && !st.beep && st.composing_text.is_empty() && st.committed_text.is_empty());
        }

        // Live auto-compose: `ngor` + `1` commits `我`.
        for b in b"ngor" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let ngor_open = sess.snapshot(&rt, true);
        assert!(ngor_open.candidate_visible && ngor_open.candidates.first().map(|s| s.as_str()) == Some("我"));
        let ngor_commit = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(ngor_commit.committed_text, "我");

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_yahoo_keykey_cj3_digit_numpad_and_buffered_beep_parity() {
        let root = std::env::temp_dir().join(format!("kk_cj3_yahoo_parity_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let cj_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie 3\n%selkey 123456789\n%keyname begin\na 日\nb 月\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nb 月\nhi 么\nhi 鬼\n%chardef end\n",
        )
        .unwrap();
        let mixed_punct = CinTable::parse_str(
            "Punctuations-cj-mixedwidth-cin",
            "%gen_inp\n%ename MixedPunct\n%keyname begin\n%keyname end\n%chardef begin\n< <\n< ,\n%chardef end\n",
        )
        .unwrap();
        let mut bpmf_fwd: BTreeMap<String, Vec<String>> = BTreeMap::new();
        let mut buf = BopomofoReadingBuffer::new(KeyboardLayout::Standard);
        buf.combine_key('1');
        buf.combine_key('8');
        bpmf_fwd.insert(buf.absolute_order_query_string(), vec!["八".to_string(), "巴".to_string()]);
        let mut assoc: BTreeMap<String, String> = BTreeMap::new();
        assoc.insert("日".to_string(), "本,子".to_string());

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.8-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd,
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj_cin, mixed_punct],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-cj-cin</string><key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array></dict></plist>",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseOverrideTable</key><string>Punctuations-cj-mixedwidth-cin</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Idle top-row digits 0..9 pass through untouched (OVIMGeneric.cpp:434-440, RPCService.cpp:584-595, BaseIME.cpp:397-426).
        for d in b'0'..=b'9' {
            assert!(!sess.test_ov_key(&mut rt, d as u32, 0));
            let st = sess.handle_ov_key(&mut rt, d as u32, 0, "");
            assert!(!st.handled && !st.beep && st.committed_text.is_empty() && st.composing_text.is_empty());
        }

        // 2. Idle physical Numpad passes through untouched.
        assert!(!sess.test_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK));
        let np_idle = sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        assert!(!np_idle.handled && !np_idle.beep && np_idle.committed_text.is_empty());

        // 3. Buffered radical `a` (`日`) + top-row `3` (no candidate panel open):
        //    strictly beeps, commits nothing, and preserves `日` (OVIMGeneric.cpp:444-449).
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(sess.test_ov_key(&mut rt, b'3' as u32, 0));
        let buf_digit = sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
        assert!(buf_digit.handled && buf_digit.beep, "buffered CJ3 + top-row digit must beep");
        assert!(buf_digit.committed_text.is_empty(), "buffered CJ3 + top-row digit must not auto-commit");
        assert_eq!(buf_digit.composing_text, "日", "buffered CJ3 reading must remain intact");

        // Pressing Space right after still commits `日` and opens AssociatedPhrase (`本`, `子`).
        let committed_ri = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(committed_ri.committed_text, "日");
        assert!(committed_ri.candidate_visible);
        // Unshifted `3` does not belong to AssociatedPhrase; test_ov_key returns false without dismissing,
        // and dismiss_associated_candidates_if_any hides it cleanly.
        assert!(!sess.test_ov_key(&mut rt, b'3' as u32, 0));
        assert!(sess.is_candidate_visible());
        let dismissed = sess.dismiss_associated_candidates_if_any(&rt).expect("associated dismissed");
        assert!(!dismissed.handled && dismissed.state_changed && !dismissed.candidate_visible);
        assert!(!sess.is_candidate_visible());

        // 4. Buffered radical `a` (`日`) + physical Numpad `7` discards `日` without beeping and commits `7`
        //    (RPCService.cpp:537-548, OVIMGeneric.cpp:424, 477-485).
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(sess.test_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK));
        let buf_np = sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        assert!(buf_np.handled && !buf_np.beep);
        assert_eq!(buf_np.committed_text, "7");
        assert!(buf_np.composing_text.is_empty());

        // 5. Modal candidate panel (`hi` + Space -> `么`, `鬼`): top-row `2` and Numpad `2` both pick `鬼`
        //    (PVCandidate.h:227-238 and OVKey.h:93-102 ignore NumLock/DirectText when matching selection keys).
        for mods in [0u32, MOD_NUMLOCK] {
            sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
            sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
            let panel = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert!(panel.candidate_visible && panel.candidates == vec!["么", "鬼"]);
            assert!(sess.test_ov_key(&mut rt, b'2' as u32, mods));
            let pick = sess.handle_ov_key(&mut rt, b'2' as u32, mods, "");
            assert_eq!(pick.committed_text, "鬼");
            let _ = sess.dismiss_associated_candidates_if_any(&rt);
        }

        // 6. Override-table punctuation popup (`<` with empty generic_keys) closes on Backspace.
        let punct_open = sess.handle_ov_key(&mut rt, b'<' as u32, MOD_SHIFT, "");
        assert!(punct_open.handled && punct_open.candidate_visible);
        assert!(sess.test_ov_key(&mut rt, KEY_BACKSPACE, 0));
        let punct_close = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(punct_close.handled && !punct_close.candidate_visible);

        // 7. TraditionalMandarin physical Numpad & non-empty bpmf tail beep.
        assert!(rt.set_primary_input_method("TraditionalMandarin"));
        assert!(!sess.test_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK));
        let tm_idle_np = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert!(!tm_idle_np.handled && tm_idle_np.composing_text.is_empty());
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, ""); // ㄅ
        assert!(sess.test_ov_key(&mut rt, b'=' as u32, 0));
        let tm_bad = sess.handle_ov_key(&mut rt, b'=' as u32, 0, "");
        assert!(tm_bad.handled && tm_bad.beep && tm_bad.composing_text == "ㄅ");
        assert!(sess.test_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK));
        let tm_np = sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        assert!(tm_np.handled && !tm_np.beep && tm_np.committed_text == "7" && tm_np.composing_text.is_empty());

        drop(sess);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_ov_key_matches_handle_ov_key_across_all_ims_and_states() {
        let root = std::env::temp_dir().join(format!("kk_test_ov_key_inv_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "_punctuation_list".to_string(),
            vec![("，".to_string(), -1.0, 0.0), ("。".to_string(), -1.1, 0.0)],
        );
        unigrams.insert("_ctrl_,".to_string(), vec![("，".to_string(), -1.0, 0.0)]);
        unigrams.insert("_punctuation_<".to_string(), vec![("，".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:ngo".to_string(), vec![("我".to_string(), -1.0, 0.0), ("傲".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:hai".to_string(), vec![("係".to_string(), -1.0, 0.0)]);
        unigrams.insert("@P:ni".to_string(), vec![("你".to_string(), -1.0, 0.0), ("擬".to_string(), -1.5, 0.0)]);
        unigrams.insert("@P:hao".to_string(), vec![("好".to_string(), -1.0, 0.0)]);
        unigrams.insert("@P:ni-hao".to_string(), vec![("你好".to_string(), -0.8, 0.0)]);
        unigrams.insert("@PT:ni3".to_string(), vec![("你".to_string(), -1.0, 0.0), ("擬".to_string(), -1.5, 0.0)]);
        unigrams.insert("@PT:hao3".to_string(), vec![("好".to_string(), -1.0, 0.0)]);
        let mut bpmf_buf = BopomofoReadingBuffer::new(KeyboardLayout::Standard);
        bpmf_buf.combine_key('1');
        bpmf_buf.combine_key('8');
        let ba_key = bpmf_buf.absolute_order_query_string();
        unigrams.insert(ba_key.clone(), vec![("八".to_string(), -1.0, 0.0), ("巴".to_string(), -1.2, 0.0)]);
        let mut bpmf_fwd: BTreeMap<String, Vec<String>> = BTreeMap::new();
        bpmf_fwd.insert(ba_key, vec!["八".to_string(), "巴".to_string()]);
        let mut assoc: BTreeMap<String, String> = BTreeMap::new();
        assoc.insert("日".to_string(), "本,子".to_string());
        assoc.insert("我".to_string(), "們,的".to_string());

        let system_cins = vec![
            CinTable::parse_str("Generic-Relaxhk-cin", "%gen_inp\n%ename RelaxHK\n%selkey 1234567890\n%endkey 123456\n%keyname begin\nn n\ng g\no o\n1 1\n%keyname end\n%chardef begin\nngo 我\nngo 傲\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-cj-cin", "%gen_inp\n%ename Cangjie 3\n%selkey 123456789\n%keyname begin\na 日\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nhi 么\nhi 鬼\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-simplex-cin", "%gen_inp\n%ename Quick 3\n%selkey 123456789\n%keyname begin\na 日\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nhi 凡\nhi 么\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-cj5-hk-cin", "%gen_inp\n%ename Cangjie5HK\n%selkey 123456789\n%keyname begin\na 日\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nhi 么\nhi 鬼\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-simplex5-hk-cin", "%gen_inp\n%ename Quick5HK\n%selkey 123456789\n%keyname begin\na 日\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nhi 凡\nhi 么\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-stroke5-cin", "%gen_inp\n%ename Stroke5\n%selkey 123456789\n%keyname begin\nh 一\ns 丨\n%keyname end\n%chardef begin\nh 一\nh 丁\n%chardef end\n").unwrap(),
            // Multi-entry UseOverrideTable (`module_id != active_im`) with an unused `%keyname` `q`
            // and default `match_zero_or_more_char = Some('*')` for override-popup fallthrough tests.
            CinTable::parse_str("Punctuations-multi-override-cin", "%gen_inp\n%ename MultiOverride\n%selkey 123456789\n%keyname begin\n- －\nq q\n%keyname end\n%chardef begin\n- －\n- ─\n%chardef end\n").unwrap(),
        ];

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.8-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd,
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins,
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-cj-cin</string><key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array></dict></plist>",
        )
        .unwrap();
        let user_gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&user_gen_dir).unwrap();
        // Case-sensitive `%keep_key_case` table paired with the multi-entry override table.
        fs::write(
            user_gen_dir.join("case.cin"),
            "%gen_inp\n%ename CaseSens\n%keep_key_case\n%selkey 123456789\n%keyname begin\na a\n%keyname end\n%chardef begin\na 甲\na 乙\n%chardef end\n",
        )
        .unwrap();
        // Non-digit `%selkey` live-compose table with an unused `%keyname` digit `9` at max_radical_length=1.
        fs::write(
            user_gen_dir.join("livemax.cin"),
            "%gen_inp\n%ename LiveMax\n%selkey asdfghjkl\n%keyname begin\nz z\n9 9\n%keyname end\n%chardef begin\nz 甲\nz 乙\n%chardef end\n",
        )
        .unwrap();
        let override_plist = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseOverrideTable</key><string>Punctuations-multi-override-cin</string></dict></plist>";
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-simplex5-hk-cin.plist"),
            override_plist,
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-case-cin.plist"),
            override_plist,
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-livemax-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><string>true</string><key>MaximumRadicalLength</key><string>1</string></dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();

        let mut key_codes: Vec<u32> = vec![
            KEY_BACKSPACE, KEY_TAB, KEY_RETURN, KEY_ESC, KEY_SPACE, KEY_DELETE,
            KEY_HOME, KEY_END, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_PAGE_UP, KEY_PAGE_DOWN,
        ];
        key_codes.extend(33u32..=126u32);
        let mod_sets: &[u32] = &[
            0,
            MOD_SHIFT,
            MOD_CAPSLOCK,
            MOD_CAPSLOCK | MOD_SHIFT,
            MOD_CTRL,
            MOD_ALT,
            MOD_CTRL | MOD_ALT,
            MOD_NUMLOCK,
            MOD_SHIFT | MOD_CTRL,
            MOD_SHIFT | MOD_ALT,
            MOD_SHIFT | MOD_NUMLOCK,
            MOD_CTRL | MOD_NUMLOCK,
            MOD_ALT | MOD_NUMLOCK,
            MOD_CAPSLOCK | MOD_CTRL,
            MOD_CAPSLOCK | MOD_ALT,
            MOD_CAPSLOCK | MOD_NUMLOCK,
        ];

        let snap_sig = |s: &EngineSession, r: &EngineRuntime| {
            let sp = s.snapshot(r, false);
            (
                (
                    s.is_composing(),
                    s.is_candidate_visible(),
                    sp.composing_text,
                    sp.cursor_index_utf16,
                    sp.candidate_visible,
                    sp.highlighted_candidate_index,
                    sp.current_page,
                ),
                (
                    sp.page_count,
                    sp.candidates,
                    sp.selection_keys,
                    sp.tool_tip_text,
                    sp.beep,
                    sp.committed_text,
                    sp.candidate_in_control,
                ),
            )
        };

        let ims = [
            "Generic-cj-cin",
            "Generic-simplex-cin",
            "Generic-cj5-hk-cin",
            "Generic-simplex5-hk-cin",
            "Generic-Relaxhk-cin",
            "Generic-stroke5-cin",
            "Generic-case-cin",
            "Generic-livemax-cin",
            "SmartCantonese",
            "HanyuPinyin",
            "SmartMandarin",
            "TraditionalMandarin",
        ];

        for im in ims {
            assert!(rt.set_primary_input_method(im), "set IM {im}");
            let states: Vec<(&str, Vec<(u32, u32)>)> = match im {
                "SmartCantonese" => vec![
                    ("idle", vec![]),
                    ("live_end", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0)]),
                    ("live_home", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0), (KEY_HOME, 0)]),
                    ("focused", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0), (KEY_DOWN, 0)]),
                    ("associated", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0), (KEY_RETURN, 0)]),
                ],
                "HanyuPinyin" => vec![
                    ("idle", vec![]),
                    ("live", vec![(b'n' as u32, 0), (b'i' as u32, 0)]),
                    ("focused", vec![(b'n' as u32, 0), (b'i' as u32, 0), (KEY_DOWN, 0)]),
                    ("associated", vec![(b'n' as u32, 0), (b'i' as u32, 0), (KEY_SPACE, 0)]),
                ],
                "SmartMandarin" => vec![
                    ("idle", vec![]),
                    ("bpmf", vec![(b'1' as u32, 0)]),
                    ("smart_end", vec![(b'1' as u32, 0), (b'8' as u32, 0), (KEY_SPACE, 0)]),
                    ("smart_home", vec![(b'1' as u32, 0), (b'8' as u32, 0), (KEY_SPACE, 0), (KEY_HOME, 0)]),
                    ("modal", vec![(b'1' as u32, 0), (b'8' as u32, 0), (KEY_SPACE, 0), (KEY_DOWN, 0)]),
                ],
                "TraditionalMandarin" => vec![
                    ("idle", vec![]),
                    ("bpmf", vec![(b'1' as u32, 0)]),
                    ("modal", vec![(b'1' as u32, 0), (b'8' as u32, 0), (KEY_SPACE, 0)]),
                ],
                "Generic-Relaxhk-cin" => vec![
                    ("idle", vec![]),
                    ("live", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0)]),
                    ("modal", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0), (KEY_SPACE, 0)]),
                    ("associated", vec![(b'n' as u32, 0), (b'g' as u32, 0), (b'o' as u32, 0), (b'1' as u32, 0)]),
                ],
                "Generic-simplex5-hk-cin" => vec![
                    ("idle", vec![]),
                    ("buffered", vec![(b'a' as u32, 0)]),
                    ("modal", vec![(b'h' as u32, 0), (b'i' as u32, 0), (KEY_SPACE, 0)]),
                    ("override_modal", vec![(b'-' as u32, 0)]),
                    ("associated", vec![(b'a' as u32, 0), (KEY_SPACE, 0)]),
                ],
                "Generic-case-cin" => vec![
                    ("idle", vec![]),
                    ("modal", vec![(b'a' as u32, 0), (KEY_SPACE, 0)]),
                    ("override_modal", vec![(b'-' as u32, 0)]),
                ],
                "Generic-livemax-cin" => vec![
                    ("idle", vec![]),
                    ("live_max", vec![(b'z' as u32, 0)]),
                ],
                "Generic-stroke5-cin" => vec![
                    ("idle", vec![]),
                    ("live", vec![(b'h' as u32, 0)]),
                ],
                _ => vec![
                    ("idle", vec![]),
                    ("buffered", vec![(b'a' as u32, 0)]),
                    ("modal", vec![(b'h' as u32, 0), (b'i' as u32, 0), (KEY_SPACE, 0)]),
                    ("associated", vec![(b'a' as u32, 0), (KEY_SPACE, 0)]),
                ],
            };

            for (state_name, setup) in states {
                for &kc in &key_codes {
                    for &mods in mod_sets {
                        let mut sess = EngineSession::new();
                        sess.activate(&mut rt);
                        for &(sk, sm) in &setup {
                            sess.handle_ov_key(&mut rt, sk, sm, "");
                        }
                        if matches!(state_name, "modal" | "override_modal" | "live_max") {
                            assert!(
                                sess.is_candidate_visible(),
                                "setup failed to open candidate panel for im={im} state={state_name}"
                            );
                        }
                        let before = snap_sig(&sess, &rt);
                        let predicted = sess.test_ov_key(&mut rt, kc, mods);
                        let after = snap_sig(&sess, &rt);
                        assert_eq!(
                            before, after,
                            "test_ov_key mutated session state for im={im} state={state_name} kc={kc} mods={mods:#x}"
                        );
                        let step = sess.handle_ov_key(&mut rt, kc, mods, "");
                        let actual = step.handled;
                        assert!(
                            actual || step.committed_text.is_empty(),
                            "handle_ov_key returned handled=false with committed_text={:?} for im={im} state={state_name} kc={kc} mods={mods:#x}",
                            step.committed_text
                        );
                        assert_eq!(
                            predicted, actual,
                            "test_ov_key mismatch for im={im} state={state_name} kc={kc} ({:?}) mods={mods:#x}: predicted={predicted} actual={actual}",
                            char::from_u32(kc)
                        );
                    }
                }
            }
        }

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_universal_yahoo_keykey_passthrough_and_punct_parity_v109() {
        let root = std::env::temp_dir().join(format!("kk_test_univ_v109_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        let punct_list: Vec<(String, f32, f32)> = (0..216)
            .map(|i| (format!("P{i}"), -1.0 - (i as f32) * 0.001, 0.0))
            .collect();
        unigrams.insert("_punctuation_list".to_string(), punct_list);
        unigrams.insert("_ctrl_?".to_string(), vec![("？".to_string(), -1.0, 0.0)]);
        unigrams.insert("_ctrl_opt_q".to_string(), vec![("┌".to_string(), -1.0, 0.0)]);
        unigrams.insert("_ctrl_opt_f".to_string(), vec![("【".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:sik".to_string(), vec![("食".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:hoeng".to_string(), vec![("香".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:gong".to_string(), vec![("港".to_string(), -1.0, 0.0)]);

        let mut ni_buf = BopomofoReadingBuffer::new(KeyboardLayout::Standard);
        for c in ['s', 'u', '3'] {
            ni_buf.combine_key(c);
        }
        let ni_key = ni_buf.absolute_order_query_string();
        let mut hao_buf = BopomofoReadingBuffer::new(KeyboardLayout::Standard);
        for c in ['c', 'l', '3'] {
            hao_buf.combine_key(c);
        }
        let hao_key = hao_buf.absolute_order_query_string();
        unigrams.insert(ni_key.clone(), vec![("你".to_string(), -1.0, 0.0)]);
        unigrams.insert(hao_key.clone(), vec![("好".to_string(), -1.0, 0.0)]);
        unigrams.insert(format!("{ni_key}-{hao_key}"), vec![("你好".to_string(), -0.5, 0.0)]);

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.9-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. TraditionalMandarin: Ctrl+0/Ctrl+1 open 216-item _punctuation_list when idle,
        //    beep & preserve reading when composing; Shift+A commits 'a' and clears reading when composing.
        assert!(rt.set_primary_input_method("TraditionalMandarin"));
        for kc in [b'0' as u32, b'1' as u32] {
            assert!(sess.test_ov_key(&mut rt, kc, MOD_CTRL));
            let st = sess.handle_ov_key(&mut rt, kc, MOD_CTRL, "");
            assert!(st.handled && st.candidate_visible && st.all_candidates.len() == 216);
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, ""); // ㄅ
        assert!(sess.test_ov_key(&mut rt, b'0' as u32, MOD_CTRL));
        let tm_c0_buf = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_CTRL, "");
        assert!(tm_c0_buf.handled && tm_c0_buf.beep && tm_c0_buf.composing_text == "ㄅ");
        assert!(sess.test_ov_key(&mut rt, b'A' as u32, MOD_SHIFT));
        let tm_sa_buf = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(tm_sa_buf.handled && !tm_sa_buf.beep && tm_sa_buf.committed_text == "a" && tm_sa_buf.composing_text.is_empty());
        assert!(sess.test_ov_key(&mut rt, b'A' as u32, MOD_SHIFT));
        let tm_sa_idle = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(tm_sa_idle.handled && tm_sa_idle.committed_text == "a");

        // 2. SmartCantonese: Ctrl+Alt+q/f (_ctrl_opt_*) & idle Ctrl+?, idle Half-Width passthrough,
        //    and mid-sentence inline insertion.
        assert!(rt.set_primary_input_method("SmartCantonese"));
        assert!(sess.test_ov_key(&mut rt, b'q' as u32, MOD_CTRL | MOD_ALT));
        assert_eq!(sess.handle_ov_key(&mut rt, b'q' as u32, MOD_CTRL | MOD_ALT, "").committed_text, "┌");
        assert!(sess.test_ov_key(&mut rt, b'f' as u32, MOD_CTRL | MOD_ALT));
        assert_eq!(sess.handle_ov_key(&mut rt, b'f' as u32, MOD_CTRL | MOD_ALT, "").committed_text, "【");
        assert!(sess.test_ov_key(&mut rt, b'?' as u32, MOD_CTRL | MOD_SHIFT));
        assert_eq!(sess.handle_ov_key(&mut rt, b'?' as u32, MOD_CTRL | MOD_SHIFT, "").committed_text, "？");
        for &(kc, mods) in &[
            (b'7' as u32, MOD_NUMLOCK),
            (b'-' as u32, MOD_NUMLOCK),
            (b'2' as u32, 0),
            (b'0' as u32, 0),
            (b'/' as u32, 0),
        ] {
            assert!(!sess.test_ov_key(&mut rt, kc, mods), "SmartCantonese idle kc={kc} mods={mods:#x}");
            let st = sess.handle_ov_key(&mut rt, kc, mods, "");
            assert!(!st.handled && st.committed_text.is_empty());
        }
        // Mid-sentence Numpad: selects candidate when live panel open, inserts inline when panel dismissed
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.test_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK));
        let sc_np_pick = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert_eq!(sc_np_pick.committed_text, "食");
        assert!(!sess.test_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK));
        assert!(!sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "").handled);

        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.cancel_candidates(&mut rt);
        assert!(sess.test_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK));
        sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        let sc_np_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(sc_np_commit.committed_text, "食7");

        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'q' as u32, MOD_CTRL | MOD_ALT, "");
        sess.handle_ov_key(&mut rt, b'f' as u32, MOD_CTRL | MOD_ALT, "");
        let sc_opt_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(sc_opt_commit.committed_text, "食┌【");

        for b in b"heunggong" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'/' as u32, 0, "");
        sess.cancel_candidates(&mut rt);
        for b in b"2026" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sc_slash_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(sc_slash_commit.committed_text, "香港/2026");

        // 3. SmartMandarin (Standard): idle Numpad passthrough, mid-sentence Numpad inline
        assert!(rt.set_primary_input_method("SmartMandarin"));
        for kc in [b'7' as u32, b'-' as u32] {
            assert!(!sess.test_ov_key(&mut rt, kc, MOD_NUMLOCK));
            let st = sess.handle_ov_key(&mut rt, kc, MOD_NUMLOCK, "");
            assert!(!st.handled && st.committed_text.is_empty());
        }
        for b in b"su3cl3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "").committed_text, "你好7");

        // 4. SmartMandarin (HanyuPinyin & Hsu): idle Numpad + unshifted digits '/' pass through,
        //    mid-sentence digits insert inline ("你好2026").
        for layout in ["HanyuPinyin", "Hsu"] {
            fs::write(
                user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"),
                format!("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>KeyboardLayout</key><string>{layout}</string></dict></plist>\n"),
            )
            .unwrap();
            rt.check_and_reload_config_if_needed(true, false);
            sess.clear();
            for &(kc, mods) in &[
                (b'7' as u32, MOD_NUMLOCK),
                (b'-' as u32, MOD_NUMLOCK),
                (b'2' as u32, 0),
                (b'0' as u32, 0),
                (b'/' as u32, 0),
            ] {
                assert!(!sess.test_ov_key(&mut rt, kc, mods), "SmartMandarin {layout} idle kc={kc} mods={mods:#x}");
                let st = sess.handle_ov_key(&mut rt, kc, mods, "");
                assert!(!st.handled && st.committed_text.is_empty());
            }
        }
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>KeyboardLayout</key><string>HanyuPinyin</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.clear();
        for b in b"ni3hao32026" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "").committed_text, "你好2026");

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1011_yahoo_keykey_parity_issues_3_and_8() {
        let root = std::env::temp_dir().join(format!(
            "kk_v1011_parity_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let bpmf_cin = CinTable {
            id: "Mandarin-bpmf-cin".to_string(),
            ename: "BPMF".to_string(),
            cname: "注音".to_string(),
            tcname: "注音".to_string(),
            scname: "注音".to_string(),
            selkey: "123456789".to_string(),
            endkey: " 3467".to_string(),
            case_sensitive: false,
            max_keystroke: Some(4),
            auto_compose: Some(false),
            keynames: BTreeMap::from([("s".into(), "ㄋ".into()), ("u".into(), "ㄧ".into()), ("3".into(), "ˇ".into())]),
            entries: BTreeMap::from([("su3".into(), vec!["你".into(), "擬".into()])]),
            reverse: std::collections::HashMap::new(),
            structural_punct_mask: 0,
        };
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.11-test".to_string(),
            unigrams: BTreeMap::from([
                ("@C:kei".to_string(), vec![
                    ("企".to_string(), -2.72, 0.0),
                    ("其".to_string(), -5.21, 0.0),
                    ("奇".to_string(), -5.80, 0.0),
                ]),
                ("@C:mo".to_string(), vec![
                    ("摸".to_string(), -5.27, 0.0),
                    ("魔".to_string(), -5.57, 0.0),
                    ("磨".to_string(), -6.14, 0.0),
                    ("摩".to_string(), -6.29, 0.0),
                    ("麼".to_string(), -6.35, 0.0),
                ]),
                ("@C:ho".to_string(), vec![("可".to_string(), -2.50, 0.0), ("何".to_string(), -3.00, 0.0)]),
                ("@CT:mo4".to_string(), vec![("磨".to_string(), -6.14, 0.0), ("魔".to_string(), -7.15, 0.0), ("摩".to_string(), -7.15, 0.0)]),
                ("@CT:mo5".to_string(), vec![("麼".to_string(), -7.15, 0.0)]),
                ("@CT:mo6".to_string(), vec![("磨".to_string(), -6.61, 0.0)]),
                ("@CT:ho2".to_string(), vec![("可".to_string(), -2.50, 0.0)]),
                ("@CR:麼".to_string(), vec![("mo1 mo5".to_string(), 0.0, 0.0)]),
                ("@CR:魔".to_string(), vec![("mo1 mo4".to_string(), 0.0, 0.0)]),
                ("@CR:摩".to_string(), vec![("mo1 mo4".to_string(), 0.0, 0.0)]),
                ("@CR:磨".to_string(), vec![("mo4 mo6".to_string(), 0.0, 0.0)]),
            ]),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![bpmf_cin],
            canned_messages_xml: "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let user_dir = root.join("user");
        let gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&gen_dir).unwrap();

        let named_cj = "\
%gen_inp
%ename MyCangjie
%cname 自訂倉頡
%keyname begin
a 日
b 月
c 金
%keyname end
%chardef begin
a 日
ab 甲
ab 乙
ab 丙
abc 晶
%chardef end
";
        let radical_cj = "\
%gen_inp
%ename PersonalTable
%cname 個人碼表
%keyname begin
a 日
b 月
c 金
d 木
e 水
f 火
g 土
h 竹
i 戈
j 十
k 大
l 中
m 一
n 弓
o 人
p 心
q 手
r 口
s 尸
t 廿
u 山
v 女
w 田
y 卜
%keyname end
%chardef begin
a 日
abc 甲
abc 乙
%chardef end
";
        fs::write(gen_dir.join("my_cangjie.cin"), named_cj).unwrap();
        fs::write(gen_dir.join("personal_rad.cin"), radical_cj).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Issue #3-4: custom Cangjie (name-detected & radical-detected) defaults ComposeWhileTyping=false,
        //    commits unique code on 1st Space, and commits Candidate #1 of 1-page duplicate list on 2nd Space.
        for (mod_id, dup_code) in [("Generic-my_cangjie-cin", "ab"), ("Generic-personal_rad-cin", "abc")] {
            assert!(rt.set_primary_input_method(mod_id), "select {mod_id}");
            let s_a = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
            assert!(!s_a.candidate_visible, "{mod_id} must default ComposeWhileTyping=false");
            assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "日");
            for b in dup_code.bytes() {
                let s = sess.handle_ov_key(&mut rt, b as u32, 0, "");
                assert!(!s.candidate_visible);
            }
            let s_open = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert!(s_open.candidate_visible && s_open.committed_text.is_empty());
            assert_eq!(s_open.candidates.first().map(String::as_str), Some("甲"));
            let s_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert_eq!(s_commit.committed_text, "甲", "{mod_id} 2nd Space must commit #1 on 1-page duplicate list");
        }
        // Even with ComposeWhileTyping=true, 1-page Cangjie duplicate commits #1 on Space (OVIMGeneric.cpp:572).
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-my_cangjie-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><string>true</string></dict></plist>\n",
        ).unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(rt.set_primary_input_method("Generic-my_cangjie-cin"));
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let live_ab = sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        assert!(live_ab.candidate_visible);
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "甲");

        // 2. Issue #3-1: SmartCantonese unfocused Delete at end beeps without excluding; Home+Backspace beeps;
        //    focused mid-buffer selection advances cursor & refreshes live candidates (`keimo` -> `奇` -> `摩` -> `奇摩`).
        assert!(rt.set_primary_input_method("SmartCantonese"));
        for b in b"keimo" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.test_ov_key(&mut rt, KEY_DELETE, 0));
        let un_del = sess.handle_ov_key(&mut rt, KEY_DELETE, 0, "");
        assert!(un_del.handled && un_del.beep && un_del.tool_tip_text.is_empty(),
            "Unfocused Delete at end must beep without exclusion, got tip={:?}", un_del.tool_tip_text);
        assert_eq!(un_del.composing_text, "企摸");

        sess.handle_ov_key(&mut rt, KEY_HOME, 0, "");
        assert!(sess.test_ov_key(&mut rt, KEY_BACKSPACE, 0));
        let home_bs = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(home_bs.handled && home_bs.beep && home_bs.composing_text == "企摸");

        let foc = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        let kei_pos = foc.candidates.iter().position(|c| c == "奇").unwrap();
        let after_kei = sess.handle_ov_key(&mut rt, (b'1' + kei_pos as u8) as u32, 0, "");
        assert!(after_kei.candidate_visible && after_kei.candidates.contains(&"摩".to_string()),
            "Selecting 奇 mid-buffer must advance cursor to mo and show 摩, foc={foc:?} kei_pos={kei_pos} after_kei={after_kei:?}");
        let mo_pos = after_kei.candidates.iter().position(|c| c == "摩").unwrap();
        let done = sess.handle_ov_key(&mut rt, (b'1' + mo_pos as u8) as u32, 0, "");
        assert_eq!(done.committed_text, "奇摩");

        // Focused Delete still excludes highlighted candidate.
        for b in b"keimo" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, KEY_HOME, 0, "");
        sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        let foc_del = sess.handle_ov_key(&mut rt, KEY_DELETE, 0, "");
        assert!(foc_del.tool_tip_text.contains("企"), "Focused Delete must exclude highlighted candidate, got {:?}", foc_del.tool_tip_text);
        sess.clear();

        // 3. Issue #8: `mo` and `moh` across all 5 SmartCantonese schemes (NewYale default first, Jyutping last), plus exact `moho` preservation.
        for scheme in ["NewYale", "Yale", "SidneyLau", "EduHK", "Jyutping"] {
            fs::write(
                user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
                format!("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>{scheme}</string></dict></plist>\n"),
            ).unwrap();
            rt.check_and_reload_config_if_needed(true, false);
            sess.clear();
            let mut s_mo = StepSnapshot::default();
            for b in b"mo" { s_mo = sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
            assert!(s_mo.candidates.contains(&"麼".to_string()), "{scheme} `mo` missing 麼: {:?}", s_mo.candidates);
            let s_moh = sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
            assert!(s_moh.candidates.contains(&"麼".to_string()), "{scheme} `moh` missing 麼: {:?}", s_moh.candidates);
            if scheme == "Jyutping" || scheme == "EduHK" {
                let s_moho = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
                // Step 2 picked `摩` for `@C:mo`, so dynamic frequency places `摩` ahead of `摸`.
                assert_eq!(s_moho.composing_text, "摩可", "{scheme} exact `moho` must prefer mo+ho");
            }
            sess.clear();
        }

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_gboard_rime_candidate_header_and_default_space() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_gboard_rime_hdr_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@C:kei".to_string(),
            vec![("企".to_string(), -2.0, 0.0), ("奇".to_string(), -2.2, 0.0)],
        );
        unigrams.insert(
            "@C:mo".to_string(),
            vec![
                ("摸".to_string(), -2.0, 0.0),
                ("摩".to_string(), -2.2, 0.0),
                ("麼".to_string(), -2.4, 0.0),
            ],
        );
        unigrams.insert(
            "@C:m".to_string(),
            vec![("唔".to_string(), -1.5, 0.0)],
        );
        unigrams.insert(
            "@C:ngo".to_string(),
            vec![("我".to_string(), -1.5, 0.0)],
        );
        unigrams.insert(
            "ㄇㄛ".to_string(),
            vec![("摸".to_string(), -1.5, 0.0)],
        );
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "2.3.1-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>FuzzyLazySounds</key><string>true</string></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let mut snap = StepSnapshot::default();
        for b in b"keimo" {
            snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(snap.candidate_header, "kei mo", "Segmented romanization header must show `kei mo`");
        assert!(snap.composing_text == "企摸", "Inline composing text stays converted Chinese, got {:?}", snap.composing_text);

        // Moving left inside the buffer displays the interior cursor bar `|`
        let left = sess.handle_ov_key(&mut rt, KEY_LEFT, 0, "");
        assert_eq!(left.candidate_header, "kei |mo", "Interior cursor must render `|` in header");

        // Shift+Left phrase marking hides candidate_header
        sess.handle_ov_key(&mut rt, KEY_END, 0, "");
        let mark = sess.handle_ov_key(&mut rt, KEY_LEFT, MOD_SHIFT, "");
        assert!(mark.candidate_header.is_empty(), "candidate_header must be empty while phrase-marking");
        sess.handle_ov_key(&mut rt, KEY_RIGHT, 0, "");

        // Pin `奇` then inspect header `奇 mo`
        sess.handle_ov_key(&mut rt, KEY_HOME, 0, "");
        let foc = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        let kei_pos = foc.candidates.iter().position(|c| c == "奇").expect("奇");
        let after_kei = sess.handle_ov_key(&mut rt, (b'1' + kei_pos as u8) as u32, 0, "");
        assert_eq!(after_kei.candidate_header, "奇 mo", "Pinned Chinese + unpinned romanization header");

        // Default Space (NextPage=false) at the progressive pin frontier keeps focus/header without committing;
        // Enter commits `奇摸` cleanly.
        let sp_pin = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(sp_pin.committed_text.is_empty() && sp_pin.candidate_visible && sp_pin.candidate_header == "奇 mo");
        let ent_pin = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(ent_pin.committed_text, "奇摸", "Enter at progressive pin frontier must commit 奇摸");
        assert!(ent_pin.candidate_header.is_empty());

        // SmartMandarin keeps candidate_header empty
        assert!(rt.set_primary_input_method("SmartMandarin"));
        sess.clear();
        let m_snap = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(m_snap.candidate_header.is_empty(), "SmartMandarin must keep candidate_header empty");

        // Fresh default Space (UseSpaceAsFirstCandidateSelectionKey omitted -> false) keeps focus/header without committing,
        // `mo` with fuzzy=true keeps `麼` without hijacking to `唔我`, and Enter commits #1 (`摸`).
        assert!(rt.set_primary_input_method("SmartCantonese"));
        sess.clear();
        for b in b"mo" {
            snap = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(snap.candidate_header, "mo");
        assert!(snap.candidates.contains(&"麼".to_string()));
        assert!(!snap.candidates.first().map(|s| s == "唔我").unwrap_or(false));
        let sp = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(sp.committed_text.is_empty() && sp.candidate_visible && sp.candidate_header == "mo");
        let ent_mo = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(ent_mo.committed_text, "摸", "Enter must commit #1 candidate immediately");
        assert!(ent_mo.candidate_header.is_empty());

        // Opt-in SendCandidate (`UseSpaceAsFirstCandidateSelectionKey = true`) commits #1 on single Space.
        let canto_plist = root.join("user").join("com.keykeywin.KeyKey.SmartCantonese.plist");
        fs::write(
            &canto_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>FuzzyLazySounds</key><string>true</string><key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string></dict></plist>",
        ).unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"mo" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sp_opt = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(sp_opt.committed_text, "摸", "Opt-in Space=SendCandidate must commit #1 immediately");
        assert!(sp_opt.candidate_header.is_empty());

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_smart_cantonese_newyale_default_and_jyutping_last() {
        const NEWYALE_RAW: &str = include_str!("../../DataTables/NewYale.cin");
        let mut newyale = CinTable::parse_str("Generic-NewYale-cin", NEWYALE_RAW)
            .expect("parse bundled NewYale.cin");
        newyale.ename = "NewYale".to_string();
        newyale.cname = "新耶魯".to_string();
        newyale.tcname = "新耶魯".to_string();
        newyale.scname = "新耶鲁".to_string();

        let root = std::env::temp_dir().join(format!(
            "kk_smart_canto_newyale_default_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@C:ngo".to_string(), vec![("我".to_string(), -2.1, -0.3)]);
        unigrams.insert("@C:hai".to_string(), vec![("係".to_string(), -2.2, -0.3)]);
        unigrams.insert("@C:hoeng".to_string(), vec![("香".to_string(), -2.5, -0.3)]);
        unigrams.insert("@C:gong".to_string(), vec![("港".to_string(), -2.5, -0.3)]);
        unigrams.insert("@C:jan".to_string(), vec![("人".to_string(), -2.0, -0.3)]);
        unigrams.insert("@C:zan".to_string(), vec![("真".to_string(), -2.3, -0.3)]);
        unigrams.insert("@C:zau".to_string(), vec![("走".to_string(), -2.4, -0.3), ("就".to_string(), -2.5, -0.3), ("舊".to_string(), -2.6, -0.3)]);
        unigrams.insert("@C:zo".to_string(), vec![("在".to_string(), -2.4, -0.3)]);
        unigrams.insert("@C:jat".to_string(), vec![("一".to_string(), -1.9, -0.3)]);
        unigrams.insert("@C:wai".to_string(), vec![("為".to_string(), -3.2, -0.3)]);
        unigrams.insert("@C:zoeng".to_string(), vec![("張".to_string(), -2.5, -0.3)]);
        unigrams.insert("@C:hok".to_string(), vec![("學".to_string(), -2.5, -0.3)]);
        unigrams.insert("@C:jau".to_string(), vec![("有".to_string(), -1.95, -0.3), ("友".to_string(), -2.5, -0.3)]);
        unigrams.insert("@C:caa".to_string(), vec![("茶".to_string(), -2.2, -0.3)]);
        unigrams.insert("@C:ng".to_string(), vec![("五".to_string(), -2.2, -0.3)]);
        unigrams.insert("@C:caang".to_string(), vec![("橙".to_string(), -2.5, -0.3), ("撐".to_string(), -2.6, -0.3)]);
        unigrams.insert("@C:ngo-hai".to_string(), vec![("我係".to_string(), -1.8, -0.25)]);
        unigrams.insert("@C:ngo-zau".to_string(), vec![("我就".to_string(), -2.4, -0.25)]);
        unigrams.insert("@C:ngo-jau".to_string(), vec![("我有".to_string(), -1.6, -0.25)]);
        unigrams.insert("@C:hoeng-gong-jan".to_string(), vec![("香港人".to_string(), -1.7, -0.25)]);
        unigrams.insert("@C:zan-hai".to_string(), vec![("真係".to_string(), -2.1, -0.25)]);
        unigrams.insert("@C:jan-hai".to_string(), vec![("人係".to_string(), -2.0, -0.25)]);
        unigrams.insert("@C:zan-wai".to_string(), vec![("真偽".to_string(), -5.8, -0.25)]);
        unigrams.insert("@C:jan-wai".to_string(), vec![("因為".to_string(), -2.0, -0.25)]);
        unigrams.insert("@C:hou".to_string(), vec![("好".to_string(), -2.0, -0.3)]);
        unigrams.insert("@C:jau-hou".to_string(), vec![("有好".to_string(), -2.0, -0.25)]);
        unigrams.insert("@C:zoeng-hok".to_string(), vec![("張學".to_string(), -2.5, -0.25)]);
        unigrams.insert("@C:zoeng-hok-jau".to_string(), vec![("張學友".to_string(), -1.8, -0.25)]);
        unigrams.insert("@C:aa".to_string(), vec![("阿".to_string(), -2.0, -0.3)]);
        unigrams.insert("@C:baa".to_string(), vec![("爸".to_string(), -2.1, -0.3)]);
        unigrams.insert("@C:aa-baa".to_string(), vec![("阿爸".to_string(), -1.7, -0.25)]);
        unigrams.insert("@CP:aa-baa".to_string(), vec![("阿爸:34".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:阿".to_string(), vec![("aa3".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:爸".to_string(), vec![("baa1".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:真".to_string(), vec![("zan1".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:人".to_string(), vec![("jan4".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:走".to_string(), vec![("zau2".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:就".to_string(), vec![("zau6".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:舊".to_string(), vec![("zau6".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:有".to_string(), vec![("jau5".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:撐".to_string(), vec![("caang3".to_string(), 0.0, 0.0)]);
        unigrams.insert("@CR:麼".to_string(), vec![("mo1".to_string(), 0.0, 0.0)]);

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.11-newyale-default-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![newyale],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string())
            .expect("init default SmartCantonese rt");
        assert_eq!(
            rt.lexicon.decoded_system_cin_count(),
            0,
            "Startup must not decode Generic-NewYale-cin before typing"
        );
        assert_eq!(rt.primary_input_method(), "SmartCantonese");
        assert_eq!(rt.smart_cantonese_config().scheme, CantoneseScheme::NewYale);

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        assert_eq!(
            rt.lexicon.decoded_system_cin_count(),
            0,
            "Activating SmartCantonese must not decode Generic-NewYale-cin before typing"
        );

        let type_keys = |sess: &mut EngineSession, rt: &mut EngineRuntime, s: &str| -> StepSnapshot {
            sess.clear();
            let mut snap = StepSnapshot::default();
            for b in s.bytes() {
                snap = sess.handle_ov_key(rt, b as u32, 0, "");
            }
            snap
        };

        // Multi-habit continuous phrases under default SmartCantonese (NewYale):
        assert_eq!(type_keys(&mut sess, &mut rt, "orhaiheungkongyan").composing_text, "我係香港人");
        assert_eq!(type_keys(&mut sess, &mut rt, "janhai").composing_text, "真係");
        assert_eq!(type_keys(&mut sess, &mut rt, "cheonghokyow").composing_text, "張學友");
        assert_eq!(type_keys(&mut sess, &mut rt, "zoenghokjau").composing_text, "張學友");
        assert_eq!(type_keys(&mut sess, &mut rt, "abaah").composing_text, "阿爸");

        // Single-character NewYale.cin rankings & anti-split:
        let caang = type_keys(&mut sess, &mut rt, "caang");
        assert_eq!(caang.composing_text, "橙");
        assert!(caang.candidates.iter().take(10).any(|c| c == "撐"), "caang missing 撐 on Page 1: {:?}", caang.candidates);

        let moh = type_keys(&mut sess, &mut rt, "moh");
        let idx_moh = moh.all_candidates.iter().position(|c| c == "麼").expect("麼 in moh");
        assert!(idx_moh < 6, "moh must place 麼 on Page 1 (expected <=#5), got #{}", idx_moh + 1);

        // Colliding `jan` / `jau`: non-Jyutping BMP strictly ahead of Jyutping BMP.
        let jan = type_keys(&mut sess, &mut rt, "jan");
        let p_zan = jan.all_candidates.iter().position(|c| c == "真").expect("真 in jan");
        let p_jan = jan.all_candidates.iter().position(|c| c == "人").expect("人 in jan");
        assert!(p_zan < 10 && p_zan < p_jan, "jan must rank 真 (#{}) before 人 (#{})", p_zan + 1, p_jan + 1);

        let jau = type_keys(&mut sess, &mut rt, "jau");
        let p_zau = jau.all_candidates.iter().position(|c| c == "走").expect("走 in jau");
        let p_jau = jau.all_candidates.iter().position(|c| c == "有").expect("有 in jau");
        assert!(p_zau < 10 && p_zau < p_jau, "jau must rank 走 (#{}) before 有 (#{})", p_zau + 1, p_jau + 1);

        // Tier 4b incomplete-prefix (`j`) and trailing partial-syllable prediction (`ngoj`) keep Jyutping strictly last.
        let pref_j = type_keys(&mut sess, &mut rt, "j");
        let p_j_non_jp = pref_j
            .all_candidates
            .iter()
            .position(|c| matches!(c.as_str(), "在" | "真" | "走"))
            .expect("non-Jyutping j* candidate on `j`");
        let p_j_jp = pref_j
            .all_candidates
            .iter()
            .position(|c| matches!(c.as_str(), "一" | "有" | "人"))
            .expect("Jyutping j* candidate on `j`");
        assert!(
            p_j_non_jp < p_j_jp,
            "Incomplete `j` must rank non-Jyutping (#{}) before Jyutping (#{}): {:?}",
            p_j_non_jp + 1,
            p_j_jp + 1,
            pref_j.all_candidates
        );
        let ngoj = type_keys(&mut sess, &mut rt, "ngoj");
        assert_eq!(ngoj.composing_text, "我就", "ngoj must predict non-Jyutping 我就 over Jyutping 我有");
        let p_ngozau = ngoj.all_candidates.iter().position(|c| c == "我就").expect("我就 in ngoj");
        let p_ngojau = ngoj.all_candidates.iter().position(|c| c == "我有").expect("我有 in ngoj");
        assert!(
            p_ngozau < p_ngojau,
            "ngoj must rank 我就 (#{}) before 我有 (#{})",
            p_ngozau + 1,
            p_ngojau + 1
        );

        // Lexicographic falsifier: `@C:zan-wai` (`真偽`, -5.80) beats `@C:jan-wai` (`因為`, -2.00)
        // across a 3.80 log10 gap on both full `janwai` and prefix-colliding trailing `janw`,
        // while deferred Jyutping `有好` (-2.00) never promotes ahead of non-Jyutping singles on `jauh`,
        // and unique-Jyutping trailing prefixes (`zoengh`, `zoenghokj`) still predict live phrases.
        let janwai = type_keys(&mut sess, &mut rt, "janwai");
        assert_eq!(janwai.composing_text, "真偽", "janwai must pick non-Jyutping 真偽 (-5.80) over 因為 (-2.00)");
        assert_eq!(janwai.candidates.first().map(|s| s.as_str()), Some("真偽"));
        let p_zw_full = janwai.all_candidates.iter().position(|c| c == "真偽").expect("真偽 in janwai");
        let p_yw_full = janwai.all_candidates.iter().position(|c| c == "因為").expect("因為 in janwai");
        assert!(p_zw_full < p_yw_full, "janwai must rank 真偽 (#{}) ahead of 因為 (#{})", p_zw_full + 1, p_yw_full + 1);

        let janw = type_keys(&mut sess, &mut rt, "janw");
        assert_eq!(janw.composing_text, "真偽", "prefix-colliding janw must predict 真偽 over 因為");
        let p_zw = janw.all_candidates.iter().position(|c| c == "真偽").expect("真偽 in janw");
        let p_yw = janw.all_candidates.iter().position(|c| c == "因為").expect("因為 in janw");
        assert!(p_zw < p_yw, "janw must rank 真偽 (#{}) ahead of 因為 (#{})", p_zw + 1, p_yw + 1);

        let jauh = type_keys(&mut sess, &mut rt, "jauh");
        let p_jauh_zau = jauh.all_candidates.iter().position(|c| c == "就").expect("就 in jauh");
        let p_jauh_yh = jauh.all_candidates.iter().position(|c| c == "有好").expect("有好 in jauh");
        assert!(
            p_jauh_zau < p_jauh_yh,
            "deferred Jyutping 有好 (#{}) must not promote ahead of non-Jyutping single 就 (#{}) on jauh",
            p_jauh_yh + 1,
            p_jauh_zau + 1
        );

        let zoengh = type_keys(&mut sess, &mut rt, "zoengh");
        assert!(
            !zoengh.composing_text.ends_with('h') && zoengh.composing_text.chars().count() == 2,
            "unique-Jyutping trailing prefix `zoengh` must predict a 2-char phrase, got `{}`",
            zoengh.composing_text
        );
        let zoenghokj = type_keys(&mut sess, &mut rt, "zoenghokj");
        assert_eq!(zoenghokj.composing_text, "張學友", "unique-Jyutping `zoenghokj` must predict 張學友");
        assert_eq!(zoenghokj.candidates.first().map(|s| s.as_str()), Some("張學友"));

        // Non-vacuous cross-key dynamic-frequency, override & bigram isolation:
        // commit via `'1'` (invoking `apply_candidate_index` -> `record_cantonese_candidate_choice` +
        // `apply_candidate_choice`), assert `rt.user_cache` is genuinely populated, and verify
        // colliding `jan`, `jau`, `janhai`, and `ngojau` stay strictly non-Jyutping first!
        let _ = type_keys(&mut sess, &mut rt, "yan");
        let c_yan = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(c_yan.committed_text, "人");
        let _ = type_keys(&mut sess, &mut rt, "yau");
        let c_yau = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(c_yau.committed_text, "有");
        let _ = type_keys(&mut sess, &mut rt, "yanhai");
        let c_yanhai = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(c_yanhai.committed_text, "人係");
        // Progressive selection on `ngoyau` (`Home` -> pick `我` -> pick `有`) records bigram ("我", "@C:jau", "有") = -0.15.
        let _ = type_keys(&mut sess, &mut rt, "ngoyau");
        let ny_home = sess.handle_ov_key(&mut rt, KEY_HOME, 0, "");
        let idx_ngo = ny_home.candidates.iter().position(|c| c == "我").expect("我 in ngoyau Home");
        let after_ngo = sess.handle_ov_key(&mut rt, (b'1' + idx_ngo as u8) as u32, 0, "");
        let idx_yau = after_ngo.candidates.iter().position(|c| c == "有").expect("有 after 我 in ngoyau");
        let c_ngoyau = sess.handle_ov_key(&mut rt, (b'1' + idx_yau as u8) as u32, 0, "");
        assert_eq!(c_ngoyau.committed_text, "我有");
        // Also populate explicit legacy overrides alongside candidate_freqs so both paths are tested.
        rt.user_cache.overrides.insert("@C:jan".to_string(), "人".to_string());
        rt.user_cache.overrides.insert("@C:jau".to_string(), "有".to_string());
        rt.user_cache.overrides.insert("@C:jan-hai".to_string(), "人係".to_string());

        assert!(
            rt.user_cache
                .candidate_freqs
                .get("@C:jan")
                .and_then(|m| m.get("人"))
                .map(|&(c, _)| c >= 1)
                .unwrap_or(false),
            "yan + '1' must genuinely populate user_cache.candidate_freqs[@C:jan][人]"
        );
        assert!(
            rt.user_cache
                .candidate_freqs
                .get("@C:jau")
                .and_then(|m| m.get("有"))
                .map(|&(c, _)| c >= 1)
                .unwrap_or(false),
            "yau + '1' must genuinely populate user_cache.candidate_freqs[@C:jau][有]"
        );
        assert!(
            rt.user_cache
                .candidate_freqs
                .get("@C:jan-hai")
                .and_then(|m| m.get("人係"))
                .map(|&(c, _)| c >= 1)
                .unwrap_or(false),
            "yanhai + '1' must genuinely populate user_cache.candidate_freqs[@C:jan-hai][人係]"
        );
        assert!(
            rt.user_cache
                .bigrams
                .contains_key(&("我".to_string(), "@C:jau".to_string(), "有".to_string())),
            "progressive ngoyau selection must populate user_cache.bigrams[(我, @C:jau, 有)]"
        );

        let jan_after = type_keys(&mut sess, &mut rt, "jan");
        assert_eq!(jan_after.composing_text, "真", "yan -> 人 must not hijack jan composing text");
        assert_eq!(jan_after.candidates.first().map(|s| s.as_str()), Some("真"), "yan -> 人 must not hijack jan #1");
        let p_zan2 = jan_after.all_candidates.iter().position(|c| c == "真").expect("真 in jan after yan");
        let p_jan2 = jan_after.all_candidates.iter().position(|c| c == "人").expect("人 in jan after yan");
        assert!(p_zan2 < p_jan2, "jan after yan -> 人 must keep 真 (#{}) ahead of 人 (#{})", p_zan2 + 1, p_jan2 + 1);

        let jau_after = type_keys(&mut sess, &mut rt, "jau");
        assert_ne!(jau_after.composing_text, "有", "yau -> 有 must not hijack jau composing text");
        let p_zau2 = jau_after.all_candidates.iter().position(|c| c == "走").expect("走 in jau after yau");
        let p_jau2 = jau_after.all_candidates.iter().position(|c| c == "有").expect("有 in jau after yau");
        assert!(p_zau2 < 10 && p_zau2 < p_jau2, "jau after yau -> 有 must keep 走 (#{}) ahead of 有 (#{})", p_zau2 + 1, p_jau2 + 1);

        let janhai_after = type_keys(&mut sess, &mut rt, "janhai");
        assert_eq!(janhai_after.composing_text, "真係", "yanhai -> 人係 must not hijack janhai");
        let p_zh = janhai_after.candidates.iter().position(|c| c == "真係").expect("真係 in janhai");
        if let Some(p_jh) = janhai_after.candidates.iter().position(|c| c == "人係") {
            assert!(p_zh < p_jh, "janhai must rank 真係 (#{}) ahead of 人係 (#{})", p_zh + 1, p_jh + 1);
        }

        let ngojau_after = type_keys(&mut sess, &mut rt, "ngojau");
        assert_eq!(ngojau_after.composing_text, "我就", "learned bigram (我, @C:jau, 有) must not hijack ngojau");
        assert_eq!(ngojau_after.candidates.first().map(|s| s.as_str()), Some("我就"));
        if let Some(p_ny) = ngojau_after.all_candidates.iter().position(|c| c == "我有") {
            let p_nz = ngojau_after.all_candidates.iter().position(|c| c == "我就").expect("我就 in ngojau");
            assert!(p_nz < p_ny, "ngojau must rank 我就 (#{}) ahead of 我有 (#{})", p_nz + 1, p_ny + 1);
        }

        // SmartCantonese (NewYale) suppresses redundant ReverseLookup-Generic-NewYale-cin self-tooltips,
        // while switching scheme to Yale or using another IM still displays `新耶魯反查`.
        assert!(rt.set_reverse_lookup("ReverseLookup-Generic-NewYale-cin"));
        assert_eq!(
            rt.compute_reverse_lookup_tooltip("撐", "SmartCantonese"),
            "",
            "SmartCantonese (NewYale) must suppress redundant ReverseLookup-Generic-NewYale-cin tooltip"
        );
        assert!(
            rt.compute_reverse_lookup_tooltip("撐", "Generic-cj5-hk-cin").contains("新耶魯反查"),
            "Non-NewYale IM must still display 新耶魯反查 tooltip"
        );
        fs::write(
            rt.user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string><key>EnableInitialAbbreviations</key><string>true</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(
            rt.compute_reverse_lookup_tooltip("撐", "SmartCantonese").contains("新耶魯反查"),
            "SmartCantonese (Yale) must still display 新耶魯反查 when explicitly selected"
        );
        let jm_after = type_keys(&mut sess, &mut rt, "jm");
        assert_ne!(jm_after.composing_text, "怎麼");
        assert_ne!(jm_after.composing_text, "有冇");
        // Restore default NewYale plist and verify multi-habit phrases remain intact.
        fs::write(
            rt.user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>NewYale</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        // Unique-Jyutping-start phrase `zoenghokjau` and multi-habit `cheonghokyow` remain intact.
        assert_eq!(type_keys(&mut sess, &mut rt, "zoenghokjau").composing_text, "張學友");
        assert_eq!(type_keys(&mut sess, &mut rt, "cheonghokyow").composing_text, "張學友");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn generic_fullwidth_tilde_and_halfwidth_override_parity() {
        let root = std::env::temp_dir().join(format!(
            "keykey_punct_parity_generic_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let make_cin = |id: &str, text: &str| {
            let mut cin = crate::cin::CinTable::parse_str(id, text).unwrap();
            cin.id = id.to_string();
            cin
        };
        let cj5_hk = make_cin(
            "Generic-cj5-hk-cin",
            "%ename cj5-hk\n%cname 倉頡五代\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        );
        let simplex5_hk = make_cin(
            "Generic-simplex5-hk-cin",
            "%ename simplex5-hk\n%cname 速成五代\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        );
        let newyale = make_cin(
            "Generic-NewYale-cin",
            "%ename NewYale\n%cname 新耶魯\n%keyname begin\nn n\ne e\ni i\nh h\n%keyname end\n%chardef begin\nneih 你\n%chardef end\n",
        );
        let cj3 = make_cin(
            "Generic-cj-cin",
            "%ename cj\n%cname 倉頡三代\n%keyname begin\na 日\n, ，\n. 。\n~ ～\n%keyname end\n%chardef begin\na 日\n, ，\n. 。\n~ ～\n%chardef end\n",
        );
        let halfwidth = make_cin(
            "Punctuations-cj-halfwidth-cin",
            "%ename half\n%cname 半形\n%keyname begin\n, ,\n. .\n~ ~\n! !\n? ?\n%keyname end\n%chardef begin\n, ,\n. .\n~ ~\n! !\n? ?\n%chardef end\n",
        );
        let mixedwidth = make_cin(
            "Punctuations-cj-mixedwidth-cin",
            "%ename mixed\n%cname 混合\n%keyname begin\n, ，\n. 。\n~ ~\n! !\n? ?\n%keyname end\n%chardef begin\n, ，\n. 。\n~ ~\n! !\n? ?\n%chardef end\n",
        );

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.12-punct-parity-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj5_hk, simplex5_hk, newyale, cj3, halfwidth, mixedwidth],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init punct parity rt");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Default full-width across HK CJ5, HK Simplex5, and NewYale: `~` -> `～`, `,` -> `，`, `.` -> `。`;
        //    `-` and `/` stay passthrough in Half-Width mode (`Section 30`).
        for im in [
            "Generic-cj5-hk-cin",
            "Generic-simplex5-hk-cin",
            "Generic-NewYale-cin",
        ] {
            rt.set_primary_input_method(im);
            sess.activate(&mut rt);
            assert!(sess.test_ov_key(&mut rt, b'~' as u32, MOD_SHIFT));
            assert_eq!(sess.handle_ov_key(&mut rt, b'~' as u32, MOD_SHIFT, "").committed_text, "～", "{im} ~");
            assert_eq!(sess.handle_ov_key(&mut rt, b',' as u32, 0, "").committed_text, "，", "{im} ,");
            assert_eq!(sess.handle_ov_key(&mut rt, b'.' as u32, 0, "").committed_text, "。", "{im} .");
            assert!(!sess.test_ov_key(&mut rt, b'-' as u32, 0), "{im} idle - must pass through");
            assert!(!sess.handle_ov_key(&mut rt, b'-' as u32, 0, "").handled, "{im} idle - handle");
            assert!(!sess.test_ov_key(&mut rt, b'=' as u32, 0), "{im} idle = must pass through");
            assert!(!sess.handle_ov_key(&mut rt, b'=' as u32, 0, "").handled, "{im} idle = handle");
            assert!(!sess.test_ov_key(&mut rt, b'/' as u32, 0), "{im} idle / must pass through");
            assert!(!sess.handle_ov_key(&mut rt, b'/' as u32, 0, "").handled, "{im} idle / handle");
            assert!(!sess.test_ov_key(&mut rt, b'@' as u32, MOD_SHIFT), "{im} idle @ must pass through");
            assert!(!sess.handle_ov_key(&mut rt, b'@' as u32, MOD_SHIFT, "").handled, "{im} idle @ handle");
        }

        // 2. Half-width override on Simplex5-HK and Gen 3 CJ (both idle and buffered `a,` -> `日,`).
        for im in ["Generic-simplex5-hk-cin", "Generic-cj-cin"] {
            fs::write(
                user_dir.join(format!("com.keykeywin.KeyKey.{im}.plist")),
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string></dict></plist>\n",
            )
            .unwrap();
        }
        rt.check_and_reload_config_if_needed(true, false);

        for im in ["Generic-simplex5-hk-cin", "Generic-cj-cin"] {
            rt.set_primary_input_method(im);
            sess.activate(&mut rt);
            assert_eq!(sess.handle_ov_key(&mut rt, b',' as u32, 0, "").committed_text, ",", "{im} half ,");
            assert_eq!(sess.handle_ov_key(&mut rt, b'.' as u32, 0, "").committed_text, ".", "{im} half .");
            assert_eq!(sess.handle_ov_key(&mut rt, b'~' as u32, MOD_SHIFT, "").committed_text, "~", "{im} half ~");
            // Buffered radical + override punctuation auto-commits cleanly without beeping.
            let _ = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
            let after_comma = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
            assert_eq!(after_comma.committed_text, "日,", "{im} buffered a, must auto-commit 日,");
            assert!(!after_comma.beep, "{im} buffered a, must not beep");
        }

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn smart_cantonese_punctuation_override_bijection() {
        let root = std::env::temp_dir().join(format!(
            "keykey_punct_parity_canto_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let make_cin = |id: &str, text: &str| {
            let mut cin = crate::cin::CinTable::parse_str(id, text).unwrap();
            cin.id = id.to_string();
            cin
        };
        let halfwidth = make_cin(
            "Punctuations-cj-halfwidth-cin",
            "%ename half\n%cname 半形\n%keyname begin\n, ,\n. .\n~ ~\n! !\n? ?\n%keyname end\n%chardef begin\n, ,\n. .\n~ ~\n! !\n? ?\n%chardef end\n",
        );
        let mixedwidth = make_cin(
            "Punctuations-cj-mixedwidth-cin",
            "%ename mixed\n%cname 混合\n%keyname begin\n, ，\n. 。\n~ ~\n! !\n? ?\n%keyname end\n%chardef begin\n, ，\n. 。\n~ ~\n! !\n? ?\n%chardef end\n",
        );
        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@C:nei".to_string(), vec![("你".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:hou".to_string(), vec![("好".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:nei-hou".to_string(), vec![("你好".to_string(), -0.5, 0.0)]);
        unigrams.insert("@C:haa".to_string(), vec![("下".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:ng".to_string(), vec![("午".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:haa-ng".to_string(), vec![("下午".to_string(), -0.5, 0.0)]);
        unigrams.insert("_punctuation_~".to_string(), vec![("～".to_string(), -1.0, 0.0)]);
        unigrams.insert("_punctuation_<".to_string(), vec![("，".to_string(), -1.0, 0.0)]);
        unigrams.insert("_punctuation_>".to_string(), vec![("。".to_string(), -1.0, 0.0)]);

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.12-canto-punct-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![halfwidth, mixedwidth],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init canto punct rt");
        rt.set_primary_input_method("SmartCantonese");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Default full-width (`UseOverrideTable == ""`):
        assert_eq!(sess.handle_ov_key(&mut rt, b',' as u32, 0, "").committed_text, "，");
        assert_eq!(sess.handle_ov_key(&mut rt, b'.' as u32, 0, "").committed_text, "。");
        assert_eq!(sess.handle_ov_key(&mut rt, b'~' as u32, MOD_SHIFT, "").committed_text, "～");

        // 2. Mixed-width override (`Punctuations-cj-mixedwidth-cin`): `,`/`.` full-width, `~`/`!` half-width.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseOverrideTable</key><string>Punctuations-cj-mixedwidth-cin</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(sess.handle_ov_key(&mut rt, b',' as u32, 0, "").committed_text, "，");
        assert_eq!(sess.handle_ov_key(&mut rt, b'.' as u32, 0, "").committed_text, "。");
        assert_eq!(sess.handle_ov_key(&mut rt, b'~' as u32, MOD_SHIFT, "").committed_text, "~");

        // 3. Half-width override (`Punctuations-cj-halfwidth-cin`): idle + inline + apostrophe separator + bijection.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);

        // Strict test_ov_key == handle_ov_key.handled bijection across idle punctuation (mapped & unmapped).
        for (k, mods, expected_handled, expected_commit) in [
            (b',' as u32, 0u32, true, ","),
            (b'.' as u32, 0u32, true, "."),
            (b'~' as u32, MOD_SHIFT, true, "~"),
            (b'/' as u32, 0u32, false, ""),
            (b'-' as u32, 0u32, false, ""),
        ] {
            let tested = sess.test_ov_key(&mut rt, k, mods);
            let snap = sess.handle_ov_key(&mut rt, k, mods, "");
            assert_eq!(tested, expected_handled, "test_ov_key mismatch for key {k}");
            assert_eq!(snap.handled, tested, "bijection mismatch for key {k}");
            assert_eq!(snap.committed_text, expected_commit, "commit mismatch for key {k}");
        }

        // Inline sentence `neihhou,` + Enter commits `你好,`.
        for b in b"neihhou" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.test_ov_key(&mut rt, b',' as u32, 0));
        let inline_comma = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        assert!(inline_comma.handled);
        assert_eq!(inline_comma.composing_text, "你好,");
        let committed = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(committed.committed_text, "你好,");

        // Apostrophe syllable separator (`haa'ng`) still splits syllables while composing.
        for b in b"haa'ng" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sep_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(sep_commit.committed_text, "下午");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_generic_exact_key_preserves_over_256_homophones_while_capping_wildcard_and_stroke5() {
        let root = std::env::temp_dir().join(format!("kk_generic_exact_cap_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        // Build a synthetic NewYale table with 300 exact homophones under `yun` (`媛` at index 258 / #259)
        // plus 160 additional distinct `y*` entries so wildcard `y*` exceeds both 128 and 256.
        let mut newyale_src = String::from(
            "%gen_inp\n%ename NewYale\n%cname 新耶魯\n%selkey 1234567890\n%auto_compose true\n%keyname begin\ny y\nu u\nn n\na a\nb b\nc c\n%keyname end\n%chardef begin\n",
        );
        for i in 0..300u32 {
            let ch = if i == 258 {
                '媛'
            } else {
                char::from_u32(0x4E00 + i).unwrap()
            };
            newyale_src.push_str(&format!("yun {ch}\n"));
        }
        for i in 0..160u32 {
            let ch = char::from_u32(0x5200 + i).unwrap();
            newyale_src.push_str(&format!("ya{i} {ch}\n"));
        }
        newyale_src.push_str("%chardef end\n");
        let newyale_cin = CinTable::parse_str("Generic-NewYale-cin", &newyale_src).unwrap();

        // Build a synthetic 5-Stroke table with 300 prefix keys starting with `h`.
        let mut stroke_src = String::from(
            "%gen_inp\n%ename Stroke5\n%cname 五筆畫\n%selkey 1234567890\n%auto_compose true\n%keyname begin\nh 一\ns 丨\np 丿\nn 丶\nz 乙\n%keyname end\n%chardef begin\nh 一\n",
        );
        let alphabet = ['h', 's', 'p', 'n', 'z'];
        for i in 0..300usize {
            let k = format!(
                "h{}{}{}{}",
                alphabet[(i / 125) % 5],
                alphabet[(i / 25) % 5],
                alphabet[(i / 5) % 5],
                alphabet[i % 5]
            );
            let ch = char::from_u32(0x6000 + i as u32).unwrap();
            stroke_src.push_str(&format!("{k} {ch}\n"));
        }
        stroke_src.push_str("%chardef end\n");
        let stroke_cin = CinTable::parse_str("Generic-stroke5-cin", &stroke_src).unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.13-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![newyale_cin, stroke_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-NewYale-cin</string></dict></plist>\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-NewYale-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><string>true</string><key>MatchZeroOrMoreChar</key><string>*</string></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Live exact-key `yun` exposes all 300 candidates (including `媛` at #259 / index 258).
        for b in b"yun" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let open = sess.snapshot(&rt, true);
        assert!(open.candidate_visible);
        assert_eq!(open.all_candidates.len(), 300);
        assert_eq!(open.page_count, 30);
        assert_eq!(open.all_candidates[258], "媛");

        // Paging 25 times with Space locks and reaches page 25 (`#251..#260`), then '9' commits `媛`.
        for _ in 0..25 {
            let _ = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        }
        let p25 = sess.snapshot(&rt, true);
        assert_eq!(p25.current_page, 25);
        assert_eq!(p25.candidates[8], "媛");
        let committed = sess.handle_ov_key(&mut rt, b'9' as u32, 0, "");
        assert_eq!(committed.committed_text, "媛");

        // 2. Pressing Delete (`handle_candidate_delete_or_exclude`) keeps all 300 exact candidates intact.
        for b in b"yun" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let after_del = sess.handle_ov_key(&mut rt, KEY_DELETE, 0, "");
        assert!(after_del.candidate_visible);
        assert_eq!(after_del.all_candidates.len(), 300);
        let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Wildcard `y*` remains strictly capped at 128 (live) and 256 (locked).
        let _ = sess.handle_ov_key(&mut rt, b'y' as u32, 0, "");
        let wc_live = sess.handle_ov_key(&mut rt, b'*' as u32, 0, "");
        assert!(wc_live.candidate_visible);
        assert_eq!(wc_live.all_candidates.len(), 128);
        let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-NewYale-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><string>false</string><key>MatchZeroOrMoreChar</key><string>*</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let _ = sess.handle_ov_key(&mut rt, b'y' as u32, 0, "");
        let _ = sess.handle_ov_key(&mut rt, b'*' as u32, 0, "");
        let wc_locked = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(wc_locked.candidate_visible);
        assert_eq!(wc_locked.all_candidates.len(), 256);
        let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. `Generic-stroke5-cin` live prefix expansion stays strictly capped at 128 (zero overflow / full-table scan).
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        let st_live = sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        assert!(st_live.candidate_visible);
        assert_eq!(st_live.all_candidates.len(), 128);

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_stroke5_opt_in_g6_numpad_one_hand_mode() {
        let root = std::env::temp_dir().join(format!("kk_stroke5_g6_numpad_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let stroke_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename Stroke5\n%tcname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\nw 一\nj 一\ns 丨\nk 丨\np 丿\na 丿\nl 丿\nn 丶\nd 丶\nu 丶\nz 乛\ni 乛\no ＊\n%keyname end\n%chardef begin\nh 一\npn 人\npn 入\npn 八\npnh 今\npns 介\npnp 從\npnn 父\npnz 分\npnhh 全\npnhs 金\npnhp 企\npnhn 令\npnhz 合\npnzz 貧\npnhsz 拿\nszhh 日\n%chardef end\n",
        )
        .unwrap();
        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5\n%tcname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        )
        .unwrap();
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.15-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![stroke_cin, cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-stroke5-cin</string></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let all_numpad_chars: &[char] = &[
            '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '+', '-', '*', '/',
        ];

        // 1. Default OFF: every physical Numpad key passes through cleanly when idle.
        for &ch in all_numpad_chars {
            assert!(
                !sess.test_ov_key(&mut rt, ch as u32, MOD_NUMLOCK),
                "Default OFF: idle NumPad '{}' must return test_ov_key=false",
                ch
            );
            let step = sess.handle_ov_key(&mut rt, ch as u32, MOD_NUMLOCK, "");
            assert!(
                !step.handled,
                "Default OFF: idle NumPad '{}' must pass through unhandled",
                ch
            );
        }

        // 2. Enable opt-in `UseNumpadStrokeKeys = true` in `Generic-stroke5-cin.plist`.
        let st5_plist = user_dir.join("com.keykeywin.KeyKey.Generic-stroke5-cin.plist");
        fs::write(
            &st5_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n  <key>UseNumpadStrokeKeys</key><string>true</string>\n</dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);

        // 2a. Other IM (`Generic-cj5-hk-cin`) ignores Stroke5's Numpad mode completely.
        assert!(rt.set_primary_input_method("Generic-cj5-hk-cin"));
        sess.activate(&mut rt);
        for &ch in all_numpad_chars {
            assert!(!sess.test_ov_key(&mut rt, ch as u32, MOD_NUMLOCK));
            assert!(!sess.handle_ov_key(&mut rt, ch as u32, MOD_NUMLOCK, "").handled);
        }
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.activate(&mut rt);

        // 2b. Idle bijection: only `7 8 9 4 5 6` start composition; `0 1 2 3 . + - * /` pass through.
        for &ch in all_numpad_chars {
            let expected = matches!(ch, '7' | '8' | '9' | '4' | '5' | '6');
            let tested = sess.test_ov_key(&mut rt, ch as u32, MOD_NUMLOCK);
            assert_eq!(
                tested, expected,
                "Idle NumPad '{}' test_ov_key mismatch",
                ch
            );
            let step = sess.handle_ov_key(&mut rt, ch as u32, MOD_NUMLOCK, "");
            assert_eq!(
                step.handled, tested,
                "Idle NumPad '{}' test_ov_key/handle_ov_key bijection mismatch",
                ch
            );
            if step.handled {
                let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
            }
        }

        // 2c. `9 4` (丿丶) -> Return commits `人`; `8 5 7 7` (丨乛一一) -> Space commits `日`.
        let s1 = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        assert!(s1.handled && s1.composing_text == "丿" && s1.candidate_visible && !s1.candidate_in_control);
        let s2 = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        assert!(s2.handled && s2.composing_text == "丿丶" && s2.candidate_visible && !s2.candidate_in_control);
        assert!(s2.page_count >= 2, "pn prefix should span at least 2 pages for paging checks");
        let commit_ren = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(commit_ren.committed_text, "人");

        let mut st_ri = StepSnapshot::default();
        for ch in [b'8', b'5', b'7', b'7'] {
            assert!(sess.test_ov_key(&mut rt, ch as u32, MOD_NUMLOCK));
            st_ri = sess.handle_ov_key(&mut rt, ch as u32, MOD_NUMLOCK, "");
        }
        assert_eq!(st_ri.composing_text, "丨乛一一");
        let commit_ri = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(commit_ri.committed_text, "日");

        // 2d. `6` wildcard (`9 4 6 5` -> `丿丶＊乛` surfaces both `分` and `合`).
        let mut st_wc = StepSnapshot::default();
        for ch in [b'9', b'4', b'6', b'5'] {
            st_wc = sess.handle_ov_key(&mut rt, ch as u32, MOD_NUMLOCK, "");
        }
        assert_eq!(st_wc.composing_text, "丿丶＊乛");
        assert!(
            st_wc.all_candidates.iter().any(|c| c == "分")
                && st_wc.all_candidates.iter().any(|c| c == "合"),
            "NumPad wildcard `9465` must surface 分 and 合, got {:?}",
            st_wc.all_candidates
        );
        let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2e. Live stroke `.` deletes last stroke (`丿丶` -> `丿` -> empty) and idle `.` passes through.
        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        let del1 = sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(del1.handled && del1.composing_text == "丿" && del1.candidate_visible);
        let del2 = sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(del2.handled && del2.composing_text.is_empty() && !del2.candidate_visible);
        let del_idle = sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(!del_idle.handled, "Idle NumPad '.' must pass through after buffer clears");

        // 2f. During live compose, NumPad `1/2/3` beep without discarding strokes, while main-keyboard
        //     top-row `2` (`!numlock`) still selects candidate #2 immediately.
        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        for guard_key in [b'1', b'2', b'3'] {
            assert!(sess.test_ov_key(&mut rt, guard_key as u32, MOD_NUMLOCK));
            let res = sess.handle_ov_key(&mut rt, guard_key as u32, MOD_NUMLOCK, "");
            assert!(
                res.handled && res.beep && res.committed_text.is_empty() && res.composing_text == "丿丶",
                "Live NumPad '{}' must beep safely without discarding strokes",
                guard_key as char
            );
        }
        let main_row_sel = sess.handle_ov_key(&mut rt, b'2' as u32, 0, "");
        assert_eq!(main_row_sel.committed_text, "入");

        // 2g. `NumPad 0` locks (`candidate_in_control=true`), `+`/`*`/`-`/`/` page, `.` unlocks back
        //     to live stroke editing, `0` re-locks -> `NumPad 2` selects `#2` (`入`), and `0` while
        //     locked commits highlighted `#1` (`人`).
        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        let locked = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(locked.handled && locked.candidate_visible && locked.candidate_in_control);
        assert_eq!(locked.current_page, 0);

        let pg_plus = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert!(pg_plus.handled && pg_plus.current_page == 1 && pg_plus.candidate_in_control);
        let pg_minus = sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        assert!(pg_minus.handled && pg_minus.current_page == 0 && pg_minus.candidate_in_control);
        let pg_star = sess.handle_ov_key(&mut rt, b'*' as u32, MOD_NUMLOCK, "");
        assert!(pg_star.handled && pg_star.current_page == 1);
        let pg_slash = sess.handle_ov_key(&mut rt, b'/' as u32, MOD_NUMLOCK, "");
        assert!(pg_slash.handled && pg_slash.current_page == 0);

        // `.` while locked unlocks back to live stroke editing (keeping `丿丶`), then `7` extends to `丿丶一`!
        let unlocked = sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(unlocked.handled && unlocked.candidate_visible && !unlocked.candidate_in_control && unlocked.composing_text == "丿丶");
        let extended = sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        assert!(extended.handled && extended.composing_text == "丿丶一");
        let popped = sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(popped.handled && popped.composing_text == "丿丶");

        // Lock with `0` -> verify MRU order (`入` promoted to #1 in step 2f, `人` at #2)
        // and select `#2` (`人`) with `NumPad 2` (promoting `人` back to #1).
        let locked2 = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(locked2.handled && locked2.candidate_in_control);
        assert_eq!(locked2.candidates[0], "入");
        assert_eq!(locked2.candidates[1], "人");
        // Verify `test_ov_key == true` for all Numpad keys while locked panel is open.
        for &ch in all_numpad_chars {
            assert!(
                sess.test_ov_key(&mut rt, ch as u32, MOD_NUMLOCK),
                "Locked NumPad '{}' must return test_ov_key=true",
                ch
            );
        }
        let pick2 = sess.handle_ov_key(&mut rt, b'2' as u32, MOD_NUMLOCK, "");
        assert!(pick2.handled && pick2.committed_text == "人");

        // Lock with `0` -> press `0` again to commit highlighted `#1` (`人`)
        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        let confirm0 = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(confirm0.handled && confirm0.committed_text == "人");

        // Live `+` directly locks & advances to page 1 without needing `0` first.
        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        let live_pg = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert!(live_pg.handled && live_pg.candidate_in_control && live_pg.current_page == 1);
        let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2h. Clearing `MatchZeroOrMoreChar = ""` disables `NumPad 6` cleanly.
        fs::write(
            &st5_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n  <key>UseNumpadStrokeKeys</key><string>true</string>\n  <key>MatchZeroOrMoreChar</key><string></string>\n</dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(!sess.test_ov_key(&mut rt, b'6' as u32, MOD_NUMLOCK));
        assert!(!sess.handle_ov_key(&mut rt, b'6' as u32, MOD_NUMLOCK, "").handled);
        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let live_no_wc6 = sess.handle_ov_key(&mut rt, b'6' as u32, MOD_NUMLOCK, "");
        assert!(live_no_wc6.handled && live_no_wc6.beep && live_no_wc6.composing_text == "丿");
        let _ = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2i. `ComposeWhileTyping = false` + `UseNumpadStrokeKeys = true`:
        //     `9 4` -> `0` opens locked list -> `.` closes candidates without leaving stale items
        //     (keeping `丿丶`) -> `7` extends to `丿丶一` -> `0` composes fresh `pnh` candidates (`今`),
        //     and `9 4` -> `0` -> `1` commits `人`.
        fs::write(
            &st5_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n  <key>UseNumpadStrokeKeys</key><string>true</string>\n  <key>ComposeWhileTyping</key><string>false</string>\n</dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let c1 = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let c2 = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        assert!(c1.handled && c2.handled && !c2.candidate_visible && c2.composing_text == "丿丶");
        let c0 = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(c0.handled && c0.candidate_visible && c0.candidate_in_control);
        let c_dot = sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(
            c_dot.handled && !c_dot.candidate_visible && c_dot.composing_text == "丿丶",
            "With ComposeWhileTyping=false, locked NumPad '.' must close candidates while keeping strokes"
        );
        let c7 = sess.handle_ov_key(&mut rt, b'7' as u32, MOD_NUMLOCK, "");
        assert!(
            c7.handled && !c7.candidate_visible && c7.composing_text == "丿丶一",
            "With ComposeWhileTyping=false, extending after '.' must keep candidates closed (no stale pn list)"
        );
        let c0_pnh = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(
            c0_pnh.handled
                && c0_pnh.candidate_visible
                && c0_pnh.candidate_in_control
                && c0_pnh.candidates.first().map(|s| s.as_str()) == Some("今"),
            "Fresh NumPad '0' on pnh must compose 今 (not stale pn), got {:?}",
            c0_pnh.candidates
        );
        let c_pick_jin = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert!(c_pick_jin.handled && c_pick_jin.committed_text == "今");

        let _ = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let _ = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        let c0_ren = sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(c0_ren.handled && c0_ren.candidate_visible && c0_ren.candidate_in_control);
        let c_pick = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert!(c_pick.handled && c_pick.committed_text == "人");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_onekey_radical_lookup_cantonese_and_bopomofo_fallback() {
        let root = std::env::temp_dir().join(format!(
            "kk_onekey_c_canto_bpmf_fallback_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5\n%tcname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nb 月\n%keyname end\n%chardef begin\na 日\nb 月\n%chardef end\n",
        )
        .unwrap();
        let simp5_cin = CinTable::parse_str(
            "Generic-simplex5-hk-cin",
            "%gen_inp\n%ename Quick5\n%tcname 速成五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nb 月\n%keyname end\n%chardef begin\na 日\nb 月\n%chardef end\n",
        )
        .unwrap();

        let mut unigrams = BTreeMap::new();
        // `日` has Cantonese `@CR:` reading; `月` intentionally has NO `@CR:` reading so Bopomofo fallback must trigger.
        unigrams.insert(
            "@CR:日".to_string(),
            vec![("jat6".to_string(), -1.0f32, 0.0f32)],
        );
        let mut bpmf_rev = BTreeMap::new();
        bpmf_rev.insert(
            "日".to_string(),
            vec![BopomofoSyllable::from_composed_string("ㄖˋ").absolute_order_string()],
        );
        bpmf_rev.insert(
            "月".to_string(),
            vec![BopomofoSyllable::from_composed_string("ㄩㄝˋ").absolute_order_string()],
        );

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.16-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev,
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj5_cin, simp5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Character with `@CR:` (`日`): emits HK Cangjie/Quick radicals + Cantonese `耶魯:` without `注音:`.
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'c' as u32, 0, "");
        let snap_ri = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(snap_ri.candidate_visible && !snap_ri.all_candidates.is_empty());
        let ri_label = &snap_ri.all_candidates[0];
        assert!(
            ri_label.contains("倉頡:日")
                && ri_label.contains("速成:日")
                && ri_label.contains("耶魯:")
                && !ri_label.contains("注音:"),
            "OneKey `ca with @CR: must show HK radicals + Cantonese 耶魯 without 注音, got: {ri_label}"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2. Character without `@CR:` (`月`): emits HK Cangjie/Quick radicals AND falls back to `注音:ㄩㄝˋ`.
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'c' as u32, 0, "");
        let snap_yue = sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        assert!(snap_yue.candidate_visible && !snap_yue.all_candidates.is_empty());
        let yue_label = &snap_yue.all_candidates[0];
        assert!(
            yue_label.contains("倉頡:月")
                && yue_label.contains("速成:月")
                && yue_label.contains("注音:ㄩㄝˋ")
                && !yue_label.contains("耶魯:"),
            "OneKey `cb without @CR: must show HK radicals AND Bopomofo fallback 注音:ㄩㄝˋ, got: {yue_label}"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1019_numpad_selection_hkscs_filter_and_legacy_color_fallback() {
        let root = std::env::temp_dir().join(format!(
            "keykey_v1019_numpad_hkscs_color_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@C:sik".to_string(),
            vec![
                ("食".to_string(), -2.0, 0.0),
                ("識".to_string(), -2.5, 0.0),
                ("色".to_string(), -3.0, 0.0),
                ("息".to_string(), -3.5, 0.0),
                ("式".to_string(), -4.0, 0.0),
                ("適".to_string(), -4.5, 0.0),
                ("釋".to_string(), -5.0, 0.0),
                ("飾".to_string(), -5.5, 0.0),
                ("昔".to_string(), -6.0, 0.0),
                ("惜".to_string(), -6.5, 0.0),
                ("熄".to_string(), -7.0, 0.0),
            ],
        );
        unigrams.insert(
            "@CT:sik6".to_string(),
            vec![("食".to_string(), -2.0, 0.0)],
        );
        unigrams.insert(
            "@CT:sik1".to_string(),
            vec![("識".to_string(), -2.0, 0.0)],
        );
        unigrams.insert("@C:faan".to_string(), vec![("飯".to_string(), -2.0, 0.0)]);
        unigrams.insert("@CT:faan6".to_string(), vec![("飯".to_string(), -2.0, 0.0)]);

        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5HK\n%tcname 倉頡五代（香港）\n%selkey 1234567890\n%keyname begin\na 日\n%keyname end\n%chardef begin\naa 日\naa 邨\naa 啲\naa 着\naa 𨋢\naa \u{2D957}\naa \u{32EB4}\naa 昌\naa 晶\naa 昍\naa 暑\naa 間\naa 晴\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.19-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        // Legacy Yahoo! KeyKey BackgroundColor / TextColor fallback keys (and explicit empty modern key override)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>OneKeyTriggerKey</key><string>`</string><key>HighlightColor</key><string>#2563EB</string><key>BackgroundColor</key><string>#111827</string><key>TextColor</key><string>#F9FAFB</string></dict></plist>\n",
        )
        .unwrap();
        // Enable AllowNumericToneInput so we verify physical Numpad STILL selects candidates while top-row '1' enters tone 1!
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CantonesePhoneticScheme</key><string>Yale</string><key>AllowNumericToneInput</key><true/></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        assert_eq!(rt.appearance.highlight_color, "#2563EB");
        assert_eq!(rt.appearance.background_color, "#111827");
        assert_eq!(rt.appearance.text_color, "#F9FAFB");

        // Explicit empty CandidateWindowBackgroundColor / CandidateWindowTextColor authoritatively resets to Theme Default
        // even if stale legacy BackgroundColor / TextColor keys remain in the plist.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>OneKeyTriggerKey</key><string>`</string><key>HighlightColor</key><string>#2563EB</string><key>CandidateWindowBackgroundColor</key><string></string><key>CandidateWindowTextColor</key><string></string><key>BackgroundColor</key><string>#111827</string><key>TextColor</key><string>#F9FAFB</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(rt.appearance.background_color, "");
        assert_eq!(rt.appearance.text_color, "");

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. SmartCantonese with AllowNumericToneInput=true:
        //    - Top-row '1' inputs tone 1 (`sik1` -> `識`);
        //    - Physical Numpad '2' (`MOD_NUMLOCK`) selects candidate #2 immediately;
        //    - Numpad '+' / '-' pages cleanly;
        //    - Out-of-range Numpad digit on page 2 (only 1 item `熄`) beeps cleanly;
        //    - `MOD_SHIFT | MOD_NUMLOCK` preserves exact `test_ov_key == handle_ov_key.handled` bijection.
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.test_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK));
        let p2 = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert_eq!(p2.current_page, 1);
        assert_eq!(p2.candidates, vec!["熄"]);
        assert!(sess.test_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK));
        let oor = sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        assert!(oor.handled && oor.beep && oor.committed_text.is_empty());
        let p1 = sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        assert_eq!(p1.current_page, 0);
        assert!(sess.test_ov_key(&mut rt, b'2' as u32, MOD_NUMLOCK));
        let pick2 = sess.handle_ov_key(&mut rt, b'2' as u32, MOD_NUMLOCK, "");
        assert_eq!(pick2.committed_text, "識");

        // Verify Shift+Numpad bijection when live & focused
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let t_shift_np = sess.test_ov_key(&mut rt, b'3' as u32, MOD_SHIFT | MOD_NUMLOCK);
        let h_shift_np = sess.handle_ov_key(&mut rt, b'3' as u32, MOD_SHIFT | MOD_NUMLOCK, "");
        assert_eq!(t_shift_np, h_shift_np.handled);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2. SmartCantonese with alphabetic `CandidateSelectionKeys = "asdfghjkl;"`:
        //    Numpad digit falls through to inline literal insertion when unfocused.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CantonesePhoneticScheme</key><string>Yale</string><key>CandidateSelectionKeys</key><string>asdfghjkl;</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"sik" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.test_ov_key(&mut rt, b'5' as u32, MOD_NUMLOCK));
        let alpha_np = sess.handle_ov_key(&mut rt, b'5' as u32, MOD_NUMLOCK, "");
        assert!(alpha_np.handled && alpha_np.committed_text.is_empty() && alpha_np.composing_text.ends_with('5'));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Issue #16 + v1.0.27: Generic-cj5-hk-cin defaults `UseCharactersSupportedByEncoding` to
        //    "BIG5-HKSCS" when unset, honors explicit "" (All Unicode) and "BIG-5" (CP950),
        //    plus universal Numpad '+' / '-' paging in Generic open candidate panel.
        assert!(rt.set_primary_input_method("Generic-cj5-hk-cin"));
        // (a) Default (unset plist) -> "BIG5-HKSCS" keeps CP950 + HKSCS (`日`, `邨`, `啲`, `着`, `𨋢`, ... = 11 items),
        //     drops rare Ext-G/H `𭥗`/`𲺴`, and Numpad +/- paging works across its 2 pages (selkey = 10/page).
        for b in b"aa" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let open_hkscs = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(open_hkscs.all_candidates.contains(&"日".to_string()));
        assert!(open_hkscs.all_candidates.contains(&"邨".to_string()));
        assert!(open_hkscs.all_candidates.contains(&"啲".to_string()));
        assert!(open_hkscs.all_candidates.contains(&"着".to_string()));
        assert!(open_hkscs.all_candidates.contains(&"𨋢".to_string()));
        assert!(!open_hkscs.all_candidates.contains(&"\u{2D957}".to_string()));
        assert!(!open_hkscs.all_candidates.contains(&"\u{32EB4}".to_string()));
        assert_eq!(open_hkscs.all_candidates.len(), 11);
        assert_eq!(open_hkscs.page_count, 2);
        let gen_p2 = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert_eq!(gen_p2.current_page, 1);
        let gen_p1 = sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        assert_eq!(gen_p1.current_page, 0);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // (b) Explicit "" -> All Unicode (all 13 items incl. rare Ext-G/H `𭥗`, `𲺴`)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj5-hk-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseCharactersSupportedByEncoding</key><string></string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"aa" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let open_all = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(open_all.all_candidates.len(), 13);
        assert!(open_all.all_candidates.contains(&"\u{2D957}".to_string()));
        assert!(open_all.all_candidates.contains(&"\u{32EB4}".to_string()));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // (c) "BIG-5" -> keeps strictly CP950 (`日`, `昌`, `晶`, `昍`, `暑`, `間`, `晴` = 7 items), hides HKSCS & rare
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj5-hk-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseCharactersSupportedByEncoding</key><string>BIG-5</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"aa" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let open_big5 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(open_big5.all_candidates.contains(&"日".to_string()));
        assert!(!open_big5.all_candidates.contains(&"邨".to_string()));
        assert!(!open_big5.all_candidates.contains(&"啲".to_string()));
        assert!(!open_big5.all_candidates.contains(&"𨋢".to_string()));
        assert!(!open_big5.all_candidates.contains(&"\u{2D957}".to_string()));
        assert_eq!(open_big5.all_candidates.len(), 7);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. Generic live-compose Numpad +/- paging locks the live candidate panel cleanly
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj5-hk-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ComposeWhileTyping</key><true/></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"aa" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let live_np_p2 = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert_eq!(live_np_p2.current_page, 1);
        assert!(live_np_p2.candidate_in_control);
        let live_np_p1 = sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        assert_eq!(live_np_p1.current_page, 0);
        assert!(live_np_p1.candidate_in_control);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 5. OneKey Numpad +/- paging works on multi-page lists while preserving leading-`=` and direct arithmetic
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'c' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let ok_step = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert!(ok_step.candidate_visible && ok_step.page_count >= 2);
        assert!(sess.test_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK));
        let ok_p2 = sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        assert_eq!(ok_p2.current_page, 1);
        assert_eq!(ok_p2.composing_text, "`caa");
        let ok_p1 = sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        assert_eq!(ok_p1.current_page, 0);
        assert_eq!(ok_p1.composing_text, "`caa");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Leading-`=` arithmetic (`=1+2`) via physical Numpad
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'=' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        let calc_res = sess.handle_ov_key(&mut rt, b'2' as u32, MOD_NUMLOCK, "");
        assert_eq!(calc_res.composing_text, "`=1+2");
        assert!(calc_res.candidates.iter().any(|c| c.starts_with('3')));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Direct leading-`=`-free addition (`1+2` -> `3`, then `+3` -> `6`) via physical Numpad
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        let calc_12 = sess.handle_ov_key(&mut rt, b'2' as u32, MOD_NUMLOCK, "");
        assert_eq!(calc_12.composing_text, "`1+2");
        assert!(calc_12.candidates.iter().any(|c| c == "3"));
        sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        let calc_123 = sess.handle_ov_key(&mut rt, b'3' as u32, MOD_NUMLOCK, "");
        assert_eq!(calc_123.composing_text, "`1+2+3");
        assert!(calc_123.candidates.iter().any(|c| c == "6"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Direct leading-`=`-free subtraction (`10-3` -> `7`) via physical Numpad
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        let calc_sub = sess.handle_ov_key(&mut rt, b'3' as u32, MOD_NUMLOCK, "");
        assert_eq!(calc_sub.composing_text, "`10-3");
        assert!(calc_sub.candidates.iter().any(|c| c == "7"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Negative-leading arithmetic (`-5+8` -> `3`) via physical Numpad
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'-' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'5' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'+' as u32, MOD_NUMLOCK, "");
        let calc_neg = sess.handle_ov_key(&mut rt, b'8' as u32, MOD_NUMLOCK, "");
        assert_eq!(calc_neg.composing_text, "`-5+8");
        assert!(calc_neg.candidates.iter().any(|c| c == "3"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1020_generic_cin_structural_punctuation_radicals_and_non_regression() {
        let root = std::env::temp_dir().join(format!(
            "keykey_v1020_punct_radicals_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        let gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&gen_dir).unwrap();

        let halfwidth_punct = CinTable::parse_str(
            "Punctuations-cj-halfwidth-cin",
            "%gen_inp\n%ename HalfWidth\n%chardef begin\n, ,\n. .\n/ /\n; ;\n' '\n[ [\n] ]\n\\ \\\n` `\n- -\n= =\n! !\n: :\n~ ~\n%chardef end\n",
        )
        .unwrap();
        let mixedwidth_punct = CinTable::parse_str(
            "Punctuations-cj-mixedwidth-cin",
            "%gen_inp\n%ename MixedWidth\n%chardef begin\n, ，\n. 。\n/ /\n; ;\n' '\n[ [\n] ]\n\\ \\\n` `\n- -\n= =\n! !\n: :\n~ ~\n%chardef end\n",
        )
        .unwrap();
        let cj3_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie 3\n%cname 倉頡三代\n%selkey 123456789\n%endkey ,./;'[]\\`-=\n%keyname begin\na 日\n, ，\n. 。\n[ 「\n] 」\n%keyname end\n%chardef begin\na 日\naa 昌\n, ，\n. 。\n[ 「\n] 」\n%chardef end\n",
        )
        .unwrap();
        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5HK\n%cname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\naa 昌\n%chardef end\n",
        )
        .unwrap();
        assert_eq!(cj3_cin.structural_punct_mask, 0);
        assert_eq!(cj5_cin.structural_punct_mask, 0);

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.20-test".to_string(),
            unigrams: BTreeMap::from([
                ("@C:nei".to_string(), vec![("你".to_string(), -2.0, 0.0)]),
                ("@CR:你".to_string(), vec![("nei5".to_string(), 0.0, 0.0)]),
            ]),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![halfwidth_punct, mixedwidth_punct, cj3_cin, cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        // Write BOTH a full-`%keyname` table AND a partial-`%keyname` (a..z + 0..9 only) table.
        let full_cin = concat!(
            "%ename SynthPunctFull\n",
            "%cname 符號字根完整\n",
            "%selkey !@#$%^&*()\n",
            "%keyname begin\n",
            "a 人\ne 馬\nl 也\nn 月\no 口\nt 木\n0 十\n1 一\n5 五\n9 九\n",
            "[ 的\n] 路\n- 兩\n= 難\n` 文\n\\ 身\n; 力\n' 年\n, ，\n. 。\n/ 我\n",
            "%keyname end\n",
            "%chardef begin\n",
            "[ 寸\n[ 的\n[n Π\n]e Σ\na- 侕\na- 倆\n=l 乜\n`5 主\n9` 丸\no;t 㗎\n,' ‘\n.1. ÷\n/.. 妳\n0\\ 丈\n",
            "%chardef end\n",
        );
        let partial_cin = concat!(
            "%ename SynthPunctPartial\n",
            "%cname 符號字根部分\n",
            "%selkey !@#$%^&*()\n",
            "%keyname begin\n",
            "a 人\no 口\n0 十\n9 九\n",
            "%keyname end\n",
            "%chardef begin\n",
            "[ 寸\n[ 的\n[n Π\n]e Σ\na- 侕\na- 倆\n=l 乜\n`5 主\n9` 丸\no;t 㗎\n,' ‘\n.1. ÷\n/.. 妳\n0\\ 丈\n",
            "%chardef end\n",
        );
        fs::write(gen_dir.join("synthfull.cin"), full_cin).unwrap();
        fs::write(gen_dir.join("synthpartial.cin"), partial_cin).unwrap();

        // Enable OneKeyTriggerKey = "`" globally to verify Bug #2 fix!
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>PrimaryInputMethod</key><string>Generic-synthfull-cin</string>\n<key>OneKeyTriggerKey</key><string>`</string>\n</dict></plist>\n",
        )
        .unwrap();

        let mut rt =
            EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let type_and_verify_bijection =
            |sess: &mut EngineSession, rt: &mut EngineRuntime, ch: char, mods: u32| -> StepSnapshot {
                let tested = sess.test_ov_key(rt, ch as u32, mods);
                let snap = sess.handle_ov_key(rt, ch as u32, mods, "");
                assert_eq!(
                    tested, snap.handled,
                    "bijection failed for '{ch}' (mods={mods:#x})"
                );
                snap
            };

        for module_id in ["Generic-synthfull-cin", "Generic-synthpartial-cin"] {
            assert!(rt.set_primary_input_method(module_id));
            for ov_table in [
                "",
                "Punctuations-cj-halfwidth-cin",
                "Punctuations-cj-mixedwidth-cin",
            ] {
                fs::write(
                    user_dir.join(format!("com.keykeywin.KeyKey.{module_id}.plist")),
                    format!(
                        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>UseOverrideTable</key><string>{ov_table}</string>\n<key>ComposeWhileTyping</key><false/>\n<key>UseDynamicFrequency</key><false/>\n</dict></plist>\n"
                    ),
                )
                .unwrap();
                rt.check_and_reload_config_if_needed(true, false);
                sess.clear();

                // Verify all 11 punctuation radicals `[ ] - = ` \ ; ' , . /` both idle (1st key) & buffered (2nd/3rd key).
                for &(seq, expected) in &[
                    ("[n", "Π"),
                    ("]e", "Σ"),
                    ("=l", "乜"),
                    ("`5", "主"),
                    ("9`", "丸"),
                    ("o;t", "㗎"),
                    (",'", "‘"),
                    (".1.", "÷"),
                    ("/..", "妳"),
                    ("0\\", "丈"),
                ] {
                    for c in seq.chars() {
                        let s = type_and_verify_bijection(&mut sess, &mut rt, c, 0);
                        assert!(
                            s.handled && s.committed_text.is_empty() && !s.composing_text.is_empty(),
                            "module={module_id} ov={ov_table} seq={seq} char='{c}' failed to buffer (snap={s:?})"
                        );
                    }
                    let commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
                    assert_eq!(
                        commit.committed_text, expected,
                        "module={module_id} ov={ov_table} seq={seq} expected {expected}"
                    );
                }

                // Multi-candidate `a-` + Space -> `%selkey !@#$%^&*()` `@` selects `倆`.
                type_and_verify_bijection(&mut sess, &mut rt, 'a', 0);
                type_and_verify_bijection(&mut sess, &mut rt, '-', 0);
                let opened = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
                assert!(opened.candidate_visible);
                assert_eq!(opened.candidates, vec!["侕", "倆"]);
                assert_eq!(opened.selection_keys, vec!['!', '@']);
                let pick2 = type_and_verify_bijection(&mut sess, &mut rt, '@', MOD_SHIFT);
                assert_eq!(pick2.committed_text, "倆");

                // Locked panel open on `a-` + Space, then pressing `[` auto-commits #1 (`侕`)
                // and immediately buffers `[` for the next character even under half/mixed override!
                type_and_verify_bijection(&mut sess, &mut rt, 'a', 0);
                type_and_verify_bijection(&mut sess, &mut rt, '-', 0);
                sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
                let next_rad = type_and_verify_bijection(&mut sess, &mut rt, '[', 0);
                assert_eq!(next_rad.committed_text, "侕");
                assert!(!next_rad.composing_text.is_empty());
                let finish_next = type_and_verify_bijection(&mut sess, &mut rt, 'n', 0);
                assert!(finish_next.committed_text.is_empty());
                let finish_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
                assert_eq!(finish_commit.committed_text, "Π");

                // Non-radical punctuation (`:`) still obeys `UseOverrideTable`.
                let colon = type_and_verify_bijection(&mut sess, &mut rt, ':', MOD_SHIFT);
                let expected_colon = if ov_table.is_empty() { "：" } else { ":" };
                assert_eq!(colon.committed_text, expected_colon);
            }

            // ComposeWhileTyping = true with half-width override: `[` opens live candidates `[寸, 的]`,
            // `@` selects `的`; `[` then `n` extends to `Π`.
            fs::write(
                user_dir.join(format!("com.keykeywin.KeyKey.{module_id}.plist")),
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string>\n<key>ComposeWhileTyping</key><true/>\n</dict></plist>\n",
            )
            .unwrap();
            rt.check_and_reload_config_if_needed(true, false);
            sess.clear();
            let live1 = type_and_verify_bijection(&mut sess, &mut rt, '[', 0);
            assert!(live1.candidate_visible && live1.candidates == vec!["寸", "的"]);
            let live_pick = type_and_verify_bijection(&mut sess, &mut rt, '@', MOD_SHIFT);
            assert_eq!(live_pick.committed_text, "的");

            let live2 = type_and_verify_bijection(&mut sess, &mut rt, '[', 0);
            assert!(live2.candidate_visible);
            let live2_ext = type_and_verify_bijection(&mut sess, &mut rt, 'n', 0);
            assert!(live2_ext.candidate_visible && live2_ext.candidates == vec!["Π"]);
            let live2_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert_eq!(live2_commit.committed_text, "Π");
        }

        // Non-regression 1: `OneKeyTriggerKey = "`"` STILL triggers OneKey on SmartCantonese & Cangjie 5.
        for non_backtick_im in ["SmartCantonese", "Generic-cj5-hk-cin"] {
            assert!(rt.set_primary_input_method(non_backtick_im));
            sess.clear();
            let ok_trig = type_and_verify_bijection(&mut sess, &mut rt, '`', 0);
            assert_eq!(ok_trig.composing_text, "`", "OneKey must still open on {non_backtick_im}");
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }

        // Non-regression 2: Cangjie 3 & Cangjie 5 with `Punctuations-cj-halfwidth-cin` keep idle `,` -> `,`
        // and buffered `a,` -> `日,`.
        for cj_im in ["Generic-cj-cin", "Generic-cj5-hk-cin"] {
            fs::write(
                user_dir.join(format!("com.keykeywin.KeyKey.{cj_im}.plist")),
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string>\n</dict></plist>\n",
            )
            .unwrap();
            assert!(rt.set_primary_input_method(cj_im));
            rt.check_and_reload_config_if_needed(true, false);
            sess.clear();
            let idle_comma = type_and_verify_bijection(&mut sess, &mut rt, ',', 0);
            assert_eq!(idle_comma.committed_text, ",");
            type_and_verify_bijection(&mut sess, &mut rt, 'a', 0);
            let buf_comma = type_and_verify_bijection(&mut sess, &mut rt, ',', 0);
            assert_eq!(buf_comma.committed_text, "日,");
            assert!(!buf_comma.beep);
        }

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_stroke5_opt_in_uiojkl_mode_and_numpad_coexistence() {
        let root = std::env::temp_dir().join(format!(
            "kk_stroke5_uiojkl_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        // Include baked macOS jklui %keyname entries matching cooked KeyKeyLexicon.klm so
        // the test proves UIOJKL mode overrides self.keynames ahead of lookup and display.
        let stroke5_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename Stroke5\n%tcname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\nw 一\nj 一\ns 丨\nk 丨\np 丿\na 丿\nl 丿\nn 丶\nd 丶\nu 丶\nz 乛\ni 乛\n%keyname end\n%chardef begin\nh 一\nhpn 大\npn 人\npn 入\npnz 分\npnhz 合\n%chardef end\n",
        )
        .unwrap();
        let bpmf_cin = CinTable::parse_str(
            "Mandarin-bpmf-cin",
            "%gen_inp\n%ename BPMF\n%selkey 123456789\n%keyname begin\ns ㄋ\n%keyname end\n%chardef begin\ns 你\n%chardef end\n",
        )
        .unwrap();
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.25-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![bpmf_cin, stroke5_cin],
            canned_messages_xml:
                "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>PrimaryInputMethod</key><string>Generic-stroke5-cin</string>\n<key>OneKeyTriggerKey</key><string>`</string>\n</dict></plist>\n",
        )
        .unwrap();
        let st5_plist = user_dir.join("com.keykeywin.KeyKey.Generic-stroke5-cin.plist");
        fs::write(
            &st5_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>UseUiojklStrokeKeys</key><true/>\n<key>UseNumpadStrokeKeys</key><true/>\n</dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. UIOJKL direct stroke mapping & preedit glyphs: u=一, i=丨, o=丿, j=丶, k=乛.
        let s_u = sess.handle_ov_key(&mut rt, b'u' as u32, 0, "");
        assert_eq!(s_u.composing_text, "一");
        assert!(s_u.candidates.iter().any(|c| c == "一"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        let s_o = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        assert_eq!(s_o.composing_text, "丿");
        let s_oj = sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        assert_eq!(s_oj.composing_text, "丿丶");
        assert!(s_oj.candidates.iter().any(|c| c == "人"));
        let committed_ren = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(committed_ren.committed_text, "人");

        // 2. UIOJKL wildcard (`l` = `＊`): `ojlk` -> `丿丶＊乛` (`pn*z`) surfaces both 分 and 合.
        for ch in ['o', 'j', 'l', 'k'] {
            assert!(sess.test_ov_key(&mut rt, ch as u32, 0));
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        let wc_snap = sess.snapshot(&rt, true);
        assert_eq!(wc_snap.composing_text, "丿丶＊乛");
        assert!(
            wc_snap.candidates.iter().any(|c| c == "分")
                && wc_snap.candidates.iter().any(|c| c == "合"),
            "UIOJKL wildcard `ojlk` must surface both 分 and 合, got {:?}",
            wc_snap.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Standard `hspnz` & `wsadz` still work alongside `UIOJKL`, and OneKey `` `coj `` finds `人`.
        for ch in ['a', 'd'] {
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "人");
        for ch in ['`', 'c', 'o', 'j'] {
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        let ok_snap = sess.snapshot(&rt, true);
        assert!(
            ok_snap.candidates.iter().any(|c| c.starts_with("人")),
            "OneKey `coj under UIOJKL mode must find 人, got {:?}",
            ok_snap.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. Coexistence with G6 Numpad (`UseNumpadStrokeKeys = true`): Numpad `9, 4, 6, 5` -> `丿丶＊乛` -> 分/合.
        for np in ['9', '4', '6', '5'] {
            assert!(sess.test_ov_key(&mut rt, np as u32, MOD_NUMLOCK));
            sess.handle_ov_key(&mut rt, np as u32, MOD_NUMLOCK, "");
        }
        let np_snap = sess.snapshot(&rt, true);
        assert_eq!(np_snap.composing_text, "丿丶＊乛");
        assert!(
            np_snap.candidates.iter().any(|c| c == "分")
                && np_snap.candidates.iter().any(|c| c == "合"),
            "G6 Numpad `9465` with UIOJKL enabled must still surface 分 and 合, got {:?}",
            np_snap.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 5. When `MatchZeroOrMoreChar` is cleared:
        //    - Idle `l` in UIOJKL mode must pass through (never fall back to `丿`).
        //    - Live `ComposeWhileTyping` multi-stroke `u` -> `o` (`丿` as stroke #2) -> `j` must
        //      extend `"一丿丶"` without beeping and surface `"大"`.
        //    - Pressing `l` while either live-composing or on a locked candidate panel must beep
        //      without auto-committing or leaking `l`, whereas pressing `o` on a locked panel must
        //      auto-commit the highlighted candidate and begin a new `"丿"` reading.
        fs::write(
            &st5_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>UseUiojklStrokeKeys</key><true/>\n<key>MatchZeroOrMoreChar</key><string></string>\n</dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(
            !sess.test_ov_key(&mut rt, b'l' as u32, 0),
            "UIOJKL `l` wildcard alias must pass through when MatchZeroOrMoreChar is empty"
        );
        assert!(!sess.handle_ov_key(&mut rt, b'l' as u32, 0, "").handled);

        // Live panel open after `u` (`一`), then `o` (`丿`) as stroke #2 and `j` (`丶`) -> `大`.
        let s_u2 = sess.handle_ov_key(&mut rt, b'u' as u32, 0, "");
        assert_eq!(s_u2.composing_text, "一");
        assert!(s_u2.candidate_visible);
        let s_uo = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        assert!(!s_uo.beep, "UIOJKL `o` (`丿`) as stroke #2 must not beep when MatchZeroOrMoreChar is empty");
        assert_eq!(s_uo.composing_text, "一丿");
        let s_uoj = sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        assert!(!s_uoj.beep);
        assert_eq!(s_uoj.composing_text, "一丿丶");
        assert!(
            s_uoj.candidates.iter().any(|c| c == "大"),
            "UIOJKL `uoj` with empty MatchZeroOrMoreChar must surface 大, got {:?}",
            s_uoj.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Live & locked candidate panel on `oj` (`[人, 入]`): `l` must beep cleanly; `o` auto-commits + starts `丿`.
        let _ = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        let s_oj2 = sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        assert_eq!(s_oj2.composing_text, "丿丶");
        assert!(s_oj2.candidate_visible);
        let s_live_l = sess.handle_ov_key(&mut rt, b'l' as u32, 0, "");
        assert!(s_live_l.handled && s_live_l.beep && s_live_l.committed_text.is_empty());
        assert_eq!(s_live_l.composing_text, "丿丶");

        let _ = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        let s_locked_l = sess.handle_ov_key(&mut rt, b'l' as u32, 0, "");
        assert!(
            s_locked_l.handled
                && s_locked_l.beep
                && s_locked_l.committed_text.is_empty()
                && s_locked_l.candidate_visible,
            "Locked panel must beep on disabled UIOJKL `l` instead of auto-committing/leaking `l`, got {:?}",
            s_locked_l
        );
        let s_locked_o = sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        assert!(
            s_locked_o.handled
                && !s_locked_o.beep
                && (s_locked_o.committed_text == "人" || s_locked_o.committed_text == "入")
                && s_locked_o.composing_text == "丿",
            "Locked panel must accept UIOJKL `o` (`丿`) to auto-commit and start a fresh `丿` reading, got {:?}",
            s_locked_o
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_associated_phrase_modes_and_custom_override_hot_reload() {
        let root = std::env::temp_dir().join(format!(
            "kk_assoc_modes_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        fs::create_dir_all(&db_dir).unwrap();

        let cj_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5\n%tcname 倉頡五代\n%selkey 123456789\n%keyname begin\nh 竹\nq 手\ni 戈\nt 廿\ng 土\nd 木\n%keyname end\n%chardef begin\nhqi 我\ntgdi 對\n%chardef end\n",
        )
        .unwrap();
        let bpmf_cin = CinTable::parse_str(
            "Mandarin-bpmf-cin",
            "%gen_inp\n%ename BPMF\n%selkey 123456789\n%keyname begin\ns ㄋ\n%keyname end\n%chardef begin\ns 你\n%chardef end\n",
        )
        .unwrap();
        let mut assoc = BTreeMap::new();
        assoc.insert("我".to_string(), "哋,係,們,覺得,國".to_string());
        assoc.insert("@W:我".to_string(), "們,的,覺得,國,想".to_string());
        assoc.insert("對".to_string(), "唔住,於,象".to_string());
        assoc.insert("@W:對".to_string(), "於,象,方".to_string());

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.26-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![bpmf_cin, cj_cin],
            canned_messages_xml:
                "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        let user_dir = root.join("user");
        fs::create_dir_all(&user_dir).unwrap();
        let loader_plist = user_dir.join("com.keykeywin.KeyKey.plist");
        fs::write(
            &loader_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string>\n<key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n</dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let commit_cj = |sess: &mut EngineSession, rt: &mut EngineRuntime, code: &str, expected: &str| {
            sess.handle_ov_key(rt, KEY_ESC, 0, "");
            for b in code.bytes() {
                sess.handle_ov_key(rt, b as u32, 0, "");
            }
            let snap = sess.handle_ov_key(rt, KEY_SPACE, 0, "");
            assert_eq!(snap.committed_text, expected);
            snap
        };

        // 1. Default (unset AssociatedPhraseMode) uses Cantonese Everyday mode.
        assert_eq!(rt.associated_phrase_mode(), AssociatedPhraseMode::Cantonese);
        let c_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert!(c_snap.candidate_visible);
        assert_eq!(c_snap.candidates.first().map(String::as_str), Some("哋"));
        assert!(c_snap.candidates.iter().any(|c| c == "們"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2. Switching AssociatedPhraseMode -> Written + live reload switches immediately to @W: table.
        fs::write(
            &loader_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n<key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string>\n<key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n<key>AssociatedPhraseMode</key><string>Written</string>\n</dict></plist>\n",
        )
        .unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        assert_eq!(rt.associated_phrase_mode(), AssociatedPhraseMode::Written);
        let w_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert!(w_snap.candidate_visible);
        assert_eq!(w_snap.candidates.first().map(String::as_str), Some("們"));
        assert!(!w_snap.candidates.iter().any(|c| c == "哋" || c == "係"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        let dui_w = commit_cj(&mut sess, &mut rt, "tgdi", "對");
        assert_eq!(dui_w.candidates.first().map(String::as_str), Some("於"));
        assert!(!dui_w.candidates.iter().any(|c| c == "唔住"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. CustomAssociatedPhrases.txt (UTF-8, UTF-16LE BOM, UTF-16BE BOM, Big5/CP950) prepends
        //    user tails in exact order with deduplication ahead of active built-in mode.
        let custom_path = user_dir.join(CUSTOM_ASSOC_FILENAME);
        let mixed_text = "# comment\n; comment\n// comment\n我\t國,家\n我們\n我的\n我 國\n";
        fs::write(&custom_path, mixed_text.as_bytes()).unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        let u8_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert_eq!(
            &u8_snap.candidates[..5],
            &["國", "家", "們", "的", "覺得"]
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // UTF-16LE with BOM
        let mut u16le = vec![0xFFu8, 0xFEu8];
        for u in "我=家,國\n".encode_utf16() {
            u16le.extend_from_slice(&u.to_le_bytes());
        }
        fs::write(&custom_path, &u16le).unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        let le_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert_eq!(&le_snap.candidates[..3], &["家", "國", "們"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // UTF-16BE with BOM
        let mut u16be = vec![0xFEu8, 0xFFu8];
        for u in "我國\n我家\n".encode_utf16() {
            u16be.extend_from_slice(&u.to_be_bytes());
        }
        fs::write(&custom_path, &u16be).unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        let be_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert_eq!(&be_snap.candidates[..3], &["國", "家", "們"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Big5/CP950 (`我` = 0xA7 0xDA, `國` = 0xB0 0xEA, `家` = 0xAE 0x61)
        let cp950_bytes: Vec<u8> = vec![
            0xA7, 0xDA, b'\t', 0xAE, 0x61, b',', 0xB0, 0xEA, b'\n',
        ];
        fs::write(&custom_path, &cp950_bytes).unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        let cp_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert_eq!(&cp_snap.candidates[..3], &["家", "國", "們"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // CSV & Chinese comma delimiters (`head,t1,t2`, long >16-char CSV row, `head，t1，t2`, `head、t1、t2`),
        // Format-B embedded-separator rejection (`我們,大家`), and normalized round-trip idempotency.
        let csv_parsed = parse_custom_associated_phrases_str(
            "我,們,國,家\n我,們,的,覺得,國,想,是,自己,在,不\n你，好，們\n他、們、人\n我們,大家\n",
        );
        assert_eq!(
            csv_parsed.get("我").map(|v| v.as_slice()),
            Some(&[
                "們".to_string(),
                "國".to_string(),
                "家".to_string(),
                "的".to_string(),
                "覺得".to_string(),
                "想".to_string(),
                "是".to_string(),
                "自己".to_string(),
                "在".to_string(),
                "不".to_string(),
            ][..])
        );
        assert_eq!(
            csv_parsed.get("你").map(|v| v.as_slice()),
            Some(&["好".to_string(), "們".to_string()][..])
        );
        assert_eq!(
            csv_parsed.get("他").map(|v| v.as_slice()),
            Some(&["們".to_string(), "人".to_string()][..])
        );
        assert!(
            !csv_parsed
                .get("我")
                .unwrap()
                .iter()
                .any(|t| t.contains(',') || t == "大家"),
            "Format-B line containing embedded tail separator must be rejected"
        );
        let mut serialized = String::new();
        for (h, tails) in &csv_parsed {
            serialized.push_str(h);
            serialized.push('\t');
            serialized.push_str(&tails.join(","));
            serialized.push('\n');
        }
        assert_eq!(
            parse_custom_associated_phrases_str(&serialized),
            csv_parsed,
            "Normalized custom associated-phrase output must round-trip idempotently"
        );

        // 3b. Transient Windows exclusive lock (share_mode(0)): preserve currently loaded
        //     custom phrases instead of wiping them, leave retry pending, and auto-load on
        //     the next non-forced stamp poll once the lock clears (both on live poll and init).
        #[cfg(windows)]
        {
            use std::os::windows::fs::OpenOptionsExt;

            fs::write(&custom_path, "我\t們,國,家,園\n".as_bytes()).unwrap();
            let excl_lock = fs::OpenOptions::new()
                .read(true)
                .write(true)
                .share_mode(0)
                .open(&custom_path)
                .unwrap();

            // Non-forced stamp poll while locked preserves prior ["家", "國"] and keeps retry pending.
            let _ = rt.check_and_reload_config_stamps_now(false);
            assert!(rt.custom_assoc_retry_pending);
            let locked_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
            assert_eq!(&locked_snap.candidates[..3], &["家", "國", "們"]);
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

            // New runtime initialized while locked starts empty with retry pending (never latches stamp).
            let mut rt_init_locked = EngineRuntime::initialize(
                rt.data_dir.clone(),
                user_dir.clone(),
                "zh_HK".to_string(),
            )
            .unwrap();
            assert!(rt_init_locked.custom_assoc.is_empty());
            assert!(rt_init_locked.custom_assoc_retry_pending);

            // Release lock WITHOUT rewriting the file: non-forced stamp poll must retry and load new tails.
            drop(excl_lock);
            assert!(rt.check_and_reload_config_stamps_now(false));
            assert!(!rt.custom_assoc_retry_pending);
            let retried_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
            assert_eq!(&retried_snap.candidates[..4], &["們", "國", "家", "園"]);
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
            assert!(!rt.check_and_reload_config_stamps_now(false));

            assert!(rt_init_locked.check_and_reload_config_stamps_now(false));
            assert!(!rt_init_locked.custom_assoc_retry_pending);
            assert_eq!(
                rt_init_locked.custom_assoc.get("我").map(|v| v.as_slice()),
                Some(
                    &[
                        "們".to_string(),
                        "國".to_string(),
                        "家".to_string(),
                        "園".to_string(),
                    ][..]
                )
            );
            assert!(!rt_init_locked.check_and_reload_config_stamps_now(false));
        }

        // 4. Deleting CustomAssociatedPhrases.txt + reload immediately restores pure built-in mode.
        fs::remove_file(&custom_path).unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, false));
        let reset_snap = commit_cj(&mut sess, &mut rt, "hqi", "我");
        assert_eq!(reset_snap.candidates.first().map(String::as_str), Some("們"));
        assert!(!reset_snap.candidates.iter().any(|c| c == "家"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1027_cangjie3_primary_order_and_big5_hkscs_defaults() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_v1027_cj3_hkscs_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        // 1. Default encoding isolation across built-in CJ/Quick vs non-CJ/Quick & custom .cin IDs
        for id in [
            "Generic-cj-cin",
            "Generic-simplex-cin",
            "Generic-cj5-hk-cin",
            "Generic-simplex5-hk-cin",
        ] {
            assert!(is_builtin_cangjie_or_quick_module(id));
            assert_eq!(GenericImConfig::defaults_for(id).use_encoding, "BIG5-HKSCS");
        }
        assert!(!GenericImConfig::defaults_for("Generic-simplex-cin").use_dynamic_frequency);
        assert!(GenericImConfig::defaults_for("Generic-simplex5-hk-cin").use_dynamic_frequency);
        for id in [
            "Generic-Relaxhk-cin",
            "Generic-NewYale-cin",
            "Generic-stroke5-cin",
            "Generic-MyCustomCj-cin",
            "Generic-MyCustomSimplex-cin",
            "Generic-HK-cin",
        ] {
            assert!(!is_builtin_cangjie_or_quick_module(id));
            assert_eq!(GenericImConfig::defaults_for(id).use_encoding, "");
        }

        let cj3 = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie 3\n%cname 倉頡三代\n%selkey 123456789\n%keyname begin\na 日\nd 木\ne 水\nh 竹\nj 十\nl 中\nm 一\nr 口\nt 廿\nv 女\nw 田\ny 卜\n%keyname end\n%chardef begin\naa 昌\naa 邨\naa \u{2D957}\ndlwv 樓\nmwyl 面\nrhhe 嚟\njjyt 𨋢\n%chardef end\n",
        )
        .unwrap();
        let quick3 = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename Quick 3\n%cname 速成三代\n%selkey 123456789\n%keyname begin\na 日\nd 木\ne 水\nh 竹\ni 戈\nj 十\nl 中\nm 一\nr 口\nt 廿\nv 女\n%keyname end\n%chardef begin\nhi 凡\nhi 鬼\ndv 樓\nml 面\nre 嚟\njt 𨋢\njt \u{2D957}\n%chardef end\n",
        )
        .unwrap();
        let cj5 = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie 5 (HK)\n%cname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nd 木\nl 中\nm 一\ns 尸\nv 女\nw 田\n%keyname end\n%chardef begin\ndllv 樓\ndlav 樓\nmwsl 面\naa 昌\naa \u{2D957}\n%chardef end\n",
        )
        .unwrap();
        let quick5 = CinTable::parse_str(
            "Generic-simplex5-hk-cin",
            "%gen_inp\n%ename Quick 5 (HK)\n%cname 速成五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nj 十\nt 廿\n%keyname end\n%chardef begin\naa 昌\naa \u{2D957}\njt 𨋢\n%chardef end\n",
        )
        .unwrap();

        let bpmf_cin = CinTable::parse_str(
            "Mandarin-bpmf-cin",
            "%gen_inp\n%ename BPMF\n%selkey 123456789\n%keyname begin\ns ㄋ\n%keyname end\n%chardef begin\ns 你\n%chardef end\n",
        )
        .unwrap();
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.27-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![bpmf_cin, cj3, quick3, cj5, quick5],
            canned_messages_xml:
                "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string()).unwrap();

        // 2. available_input_methods lists Quick 3 & Cangjie 3 strictly ahead of Quick 5 & Cangjie 5 HK
        let ids: Vec<String> = rt
            .available_input_methods()
            .into_iter()
            .map(|m| m.identifier)
            .collect();
        let idx_q3 = ids.iter().position(|id| id == "Generic-simplex-cin").unwrap();
        let idx_cj3 = ids.iter().position(|id| id == "Generic-cj-cin").unwrap();
        let idx_q5 = ids.iter().position(|id| id == "Generic-simplex5-hk-cin").unwrap();
        let idx_cj5 = ids.iter().position(|id| id == "Generic-cj5-hk-cin").unwrap();
        assert!(idx_q3 < idx_cj3 && idx_cj3 < idx_q5 && idx_q5 < idx_cj5);

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 3. Under default no-plist BIG5-HKSCS, CJ3 composes classic codes + HK chars and hides Ext-F 𭥗
        assert!(rt.set_primary_input_method("Generic-cj-cin"));
        for &(code, want) in &[("dlwv", "樓"), ("mwyl", "面"), ("rhhe", "嚟"), ("jjyt", "𨋢")] {
            for b in code.bytes() {
                sess.handle_ov_key(&mut rt, b as u32, 0, "");
            }
            let r = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert_eq!(r.committed_text, want, "CJ3 {code} must commit {want}");
        }
        for b in b"aa" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let cj3_aa = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(cj3_aa.all_candidates, vec!["昌".to_string(), "邨".to_string()]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. Explicit "" overrides CJ3 back to All Unicode (restoring 𭥗)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>UseCharactersSupportedByEncoding</key><string></string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"aa" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let cj3_all = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(cj3_all.all_candidates.contains(&"\u{2D957}".to_string()));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 5. Quick 3 defaults to BIG5-HKSCS (jt commits 𨋢 directly after filtering 𭥗; hi #1 == 凡)
        assert!(rt.set_primary_input_method("Generic-simplex-cin"));
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        let q3_hi = sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        assert_eq!(q3_hi.candidates.first().map(String::as_str), Some("凡"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        let q3_jt = sess.handle_ov_key(&mut rt, b't' as u32, 0, "");
        assert_eq!(q3_jt.committed_text, "𨋢");

        // 6. CJ5 HK still works cleanly (`dllv`/`dlav` -> `樓`, `mwsl` -> `面`) under default BIG5-HKSCS
        assert!(rt.set_primary_input_method("Generic-cj5-hk-cin"));
        for &(code, want) in &[("dllv", "樓"), ("dlav", "樓"), ("mwsl", "面")] {
            for b in code.bytes() {
                sess.handle_ov_key(&mut rt, b as u32, 0, "");
            }
            let r = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert_eq!(r.committed_text, want, "CJ5 HK {code} must commit {want}");
        }

        // 7. OneKey fallback (`cdlwv` from SmartCantonese) prefers CJ3 ahead of CJ5 HK -> finds `樓`
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        let mut ok_res = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"cdlwv" {
            ok_res = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            ok_res.candidates.iter().any(|c| c.starts_with('樓')),
            "OneKey `cdlwv` must resolve CJ3 樓, got {:?}",
            ok_res.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1028_capslock_shift_bijection_and_onekey_c_metadata() {
        let root = std::env::temp_dir().join(format!("kk_v1028_caps_onekey_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        let user_gen_dir = user_dir.join("DataTables").join("Generic");
        fs::create_dir_all(&user_gen_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "_punctuation_,".to_string(),
            vec![("，".to_string(), -1.0, 0.0)],
        );
        unigrams.insert(
            "_punctuation_.".to_string(),
            vec![("。".to_string(), -1.0, 0.0)],
        );
        unigrams.insert(
            "@C:ngo".to_string(),
            vec![("我".to_string(), -1.0, 0.0), ("傲".to_string(), -1.2, 0.0)],
        );
        unigrams.insert(
            "@CR:香".to_string(),
            vec![("heung1".to_string(), -1.0, 0.0)],
        );
        let mut ba_buf = BopomofoReadingBuffer::new(KeyboardLayout::Standard);
        ba_buf.combine_key('1');
        ba_buf.combine_key('8');
        let ba_key = ba_buf.absolute_order_query_string();
        unigrams.insert(
            ba_key.clone(),
            vec![("八".to_string(), -1.0, 0.0), ("巴".to_string(), -1.2, 0.0)],
        );

        let mut xiang_buf = BopomofoReadingBuffer::new(KeyboardLayout::Standard);
        xiang_buf.combine_key('v');
        xiang_buf.combine_key('u');
        xiang_buf.combine_key(';');
        let xiang_key = xiang_buf.absolute_order_query_string();
        unigrams.insert(xiang_key.clone(), vec![("香".to_string(), -1.0, 0.0)]);

        let mut bpmf_fwd: BTreeMap<String, Vec<String>> = BTreeMap::new();
        bpmf_fwd.insert(ba_key, vec!["八".to_string(), "巴".to_string()]);
        bpmf_fwd.insert(xiang_key.clone(), vec!["香".to_string()]);
        let mut bpmf_rev: BTreeMap<String, Vec<String>> = BTreeMap::new();
        bpmf_rev.insert("香".to_string(), vec![xiang_key]);

        let system_cins = vec![
            CinTable::parse_str(
                "Generic-cj-cin",
                "%gen_inp\n%ename Cangjie 3\n%cname 倉頡三代\n%selkey 123456789\n%keyname begin\na 日\nd 木\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nha 白\nhi 么\nhi 鬼\nhda 香\n%chardef end\n",
            )
            .unwrap(),
            CinTable::parse_str(
                "Generic-simplex-cin",
                "%gen_inp\n%ename Quick 3\n%cname 速成三代\n%selkey 123456789\n%keyname begin\na 日\nh 竹\ni 戈\n%keyname end\n%chardef begin\na 日\nha 白\nha 香\nhi 凡\nhi 么\n%chardef end\n",
            )
            .unwrap(),
            CinTable::parse_str(
                "Generic-Relaxhk-cin",
                "%gen_inp\n%ename RelaxHK\n%selkey 1234567890\n%endkey 123456\n%keyname begin\nn n\ng g\no o\n%keyname end\n%chardef begin\nngo 我\n%chardef end\n",
            )
            .unwrap(),
            CinTable::parse_str(
                "Mandarin-bpmf-cin",
                "%gen_inp\n%ename BPMF\n%selkey 123456789\n%keyname begin\ns ㄋ\n%keyname end\n%chardef begin\ns 你\n%chardef end\n",
            )
            .unwrap(),
        ];

        fs::write(
            user_gen_dir.join("keepcase28.cin"),
            "%gen_inp\n%ename KeepCase28\n%keep_key_case\n%selkey 123456789\n%keyname begin\nA 甲\na 乙\n%keyname end\n%chardef begin\nA 甲\na 乙\n%chardef end\n",
        )
        .unwrap();
        // Phonetic user .cin table containing `ha -> 哈` MUST NOT shadow built-in Cangjie/Quick OneKey `cha`.
        fs::write(
            user_gen_dir.join("phonetic28.cin"),
            "%gen_inp\n%ename Phonetic28\n%selkey 1234567890\n%keyname begin\nh h\na a\n%keyname end\n%chardef begin\nha 哈\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.28-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd,
            bpmf_rev,
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins,
            canned_messages_xml:
                "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-cj-cin</string><key>OneKeyTriggerKey</key><string>`</string></dict></plist>\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Jyutping</string><key>CandidateSelectionKeys</key><string>asdfghjkl</string></dict></plist>\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CandidateSelectionKeys</key><string>asdfghjkl</string></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 0. OneKey `c` metadata on FRESH startup in Generic-cj-cin (BEFORE SmartCantonese is ever selected):
        //    persisted RomanizationScheme=Jyutping orders 粵拼 before 耶魯.
        let mut ok_fresh = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"chda" {
            ok_fresh = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let xiang_fresh = ok_fresh
            .candidates
            .iter()
            .find(|c| c.starts_with('香'))
            .expect("Fresh OneKey `chda` must surface 香");
        assert!(
            xiang_fresh.find("粵拼:").unwrap() < xiang_fresh.find("耶魯:").unwrap(),
            "Fresh runtime starting in Generic-cj-cin must honor persisted SmartCantonese Jyutping scheme, got {xiang_fresh}"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 1. MOD_CAPSLOCK commits uppercase "A" across all 4 engine families with 1:1 test_ov_key bijection.
        for im in [
            "Generic-cj-cin",
            "Generic-simplex-cin",
            "Generic-Relaxhk-cin",
            "SmartCantonese",
            "SmartMandarin",
            "TraditionalMandarin",
        ] {
            assert!(rt.set_primary_input_method(im));
            assert!(
                sess.test_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK),
                "test_ov_key must claim CapsLock+'A' in {im}"
            );
            let step = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "");
            assert!(
                step.handled && step.committed_text == "A",
                "CapsLock+'A' in {im} must commit 'A', got {:?}",
                step.committed_text
            );
        }

        // 2. MOD_CAPSLOCK clears buffered radicals / Bopomofo, preserves ',' punctuation and '1' selection.
        assert!(rt.set_primary_input_method("Generic-cj-cin"));
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        assert!(sess.is_composing());
        let cj_caps_clear = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "");
        assert_eq!(cj_caps_clear.committed_text, "A");
        assert!(!sess.is_composing());
        let cj_comma = sess.handle_ov_key(&mut rt, b',' as u32, MOD_CAPSLOCK, "");
        assert_eq!(cj_comma.committed_text, "，");
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        let cj_open = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(cj_open.candidate_visible);
        let cj_pick = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_CAPSLOCK, "");
        assert_eq!(cj_pick.committed_text, "么");

        assert!(rt.set_primary_input_method("TraditionalMandarin"));
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert!(sess.is_composing());
        let tm_caps_clear = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "");
        assert_eq!(tm_caps_clear.committed_text, "A");
        assert!(!sess.is_composing());

        // 3. MOD_CAPSLOCK never hijacks lowercase alphabetic cand_sel_keys ("asdfghjkl").
        assert!(rt.set_primary_input_method("SmartMandarin"));
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'8' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        let sm_open = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(sm_open.candidate_visible);
        let sm_caps_block = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "");
        assert!(sm_caps_block.handled && sm_caps_block.beep && sm_caps_block.committed_text.is_empty());
        assert!(sm_caps_block.candidate_visible);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        assert!(rt.set_primary_input_method("SmartCantonese"));
        for b in b"ngo" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sc_focus = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(sc_focus.candidate_visible);
        let sc_caps_block = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "");
        assert!(sc_caps_block.handled && sc_caps_block.beep && sc_caps_block.committed_text.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. Default Shift vs ShiftKeyAlwaysCommitUppercaseCharacters=true and CapsLock+Shift.
        assert!(rt.set_primary_input_method("Generic-cj-cin"));
        assert_eq!(sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "").committed_text, "a");
        assert_eq!(
            sess.handle_ov_key(&mut rt, b'a' as u32, MOD_CAPSLOCK | MOD_SHIFT, "").committed_text,
            "A"
        );
        assert!(rt.set_primary_input_method("SmartMandarin"));
        assert_eq!(sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "").committed_text, "a");
        assert_eq!(
            sess.handle_ov_key(&mut rt, b'a' as u32, MOD_CAPSLOCK | MOD_SHIFT, "").committed_text,
            "A"
        );

        assert!(rt.set_primary_input_method("Generic-cj-cin"));
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-cj-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>ShiftKeyAlwaysCommitUppercaseCharacters</key><true/></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert_eq!(sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "").committed_text, "A");
        assert_eq!(
            sess.handle_ov_key(&mut rt, b'a' as u32, MOD_CAPSLOCK | MOD_SHIFT, "").committed_text,
            "a"
        );

        // 5. %keep_key_case custom table preserves Shift+'A' radical when CapsLock OFF, commits "A" when CapsLock ON.
        assert!(rt.set_primary_input_method("Generic-keepcase28-cin"));
        let kc_shift = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(kc_shift.handled && kc_shift.composing_text == "甲" && kc_shift.committed_text.is_empty());
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "甲");
        assert_eq!(sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "").committed_text, "A");

        // 6. OneKey `c` metadata in SmartCantonese:
        //    persisted RomanizationScheme=Jyutping orders 粵拼 before 耶魯, and phonetic user .cin `ha -> 哈`
        //    must NEVER shadow Cangjie `白` or 2-key Quick `香` when active_im is SmartCantonese/SmartMandarin.
        assert!(rt.set_primary_input_method("SmartCantonese"));
        let mut ok_cj = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"chda" {
            ok_cj = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let xiang_cj = ok_cj
            .candidates
            .iter()
            .find(|c| c.starts_with('香'))
            .expect("OneKey `chda` must surface 香");
        let pos_jp = xiang_cj.find("粵拼:").expect("OneKey `chda` must include 粵拼:");
        let pos_yale = xiang_cj.find("耶魯:").expect("OneKey `chda` must include 耶魯:");
        assert!(pos_jp < pos_yale, "Jyutping mode must order 粵拼 before 耶魯, got {xiang_cj}");
        assert!(!xiang_cj.contains("注音:"), "Cantonese default context should not clutter with 注音:, got {xiang_cj}");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        let mut ok_quick = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"cha" {
            ok_quick = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(
            ok_quick.candidates.first().map(|c| c.starts_with('白')).unwrap_or(false),
            "OneKey `cha` must keep exact Cangjie 白 first (not phonetic user table 哈), got {:?}",
            ok_quick.candidates
        );
        assert!(
            !ok_quick.candidates.iter().any(|c| c.starts_with('哈')),
            "Phonetic user .cin table must not shadow Cangjie/Quick OneKey `cha`, got {:?}",
            ok_quick.candidates
        );
        let xiang_q = ok_quick
            .candidates
            .iter()
            .find(|c| c.starts_with('香'))
            .expect("OneKey `cha` must append 2-key Quick 香 behind Cangjie 白");
        assert!(xiang_q.contains("粵拼:") && xiang_q.contains("耶魯:"), "got {xiang_q}");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        assert!(rt.set_primary_input_method("SmartMandarin"));
        // 7. Shift+A with explicit uppercase SmartMandarin CandidateSelectionKeys="ASDFGHJKL" selects candidate 1;
        //    CapsLock+A remains blocked/beeps.
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CandidateSelectionKeys</key><string>ASDFGHJKL</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'8' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "").candidate_visible);
        let sm_upper_caps = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_CAPSLOCK, "");
        assert!(sm_upper_caps.handled && sm_upper_caps.beep && sm_upper_caps.committed_text.is_empty());
        let sm_upper_shift = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(sm_upper_shift.handled && !sm_upper_shift.beep, "Shift+A must select candidate 'A' when CandidateSelectionKeys=ASDFGHJKL");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // Restore lowercase selection keys and verify Shift+A does NOT pick lowercase 'a' (beeps & stays open)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CandidateSelectionKeys</key><string>asdfghjkl</string></dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'8' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "").candidate_visible);
        let sm_lower_shift = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(
            sm_lower_shift.handled
                && sm_lower_shift.beep
                && sm_lower_shift.committed_text.is_empty()
                && sm_lower_shift.candidate_visible,
            "Shift+A with lowercase asdfghjkl must not select candidate 'a'"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        let mut ok_mand = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"chda" {
            ok_mand = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let xiang_m = ok_mand
            .candidates
            .iter()
            .find(|c| c.starts_with('香'))
            .expect("OneKey `chda` in SmartMandarin must surface 香");
        assert!(xiang_m.contains("注音:"), "SmartMandarin OneKey `c` must include 注音:, got {xiang_m}");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        assert!(rt.set_primary_input_method("SmartCantonese"));
        assert!(rt.set_reverse_lookup("ReverseLookup-Mandarin-bpmf-cin"));
        let mut ok_rev = sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"chda" {
            ok_rev = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let xiang_r = ok_rev
            .candidates
            .iter()
            .find(|c| c.starts_with('香'))
            .expect("OneKey `chda` with Mandarin ReverseLookup must surface 香");
        assert!(xiang_r.contains("注音:"), "Mandarin ReverseLookup OneKey `c` must include 注音:, got {xiang_r}");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1031_issue31_snapshot_single_commit_and_issue32_associated_paging() {
        let root = std::env::temp_dir().join(format!(
            "kkw_v1031_issues31_32_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("Data");
        let user_dir = root.join("User");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let simplex_cin = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename Quick\n%cname 速成三代\n%selkey 123456789\n%keyname begin\nn 弓\nl 中\nh 竹\ni 戈\n%keyname end\n%chardef begin\nnl 陳\nnl 陣\nhi 我\nhi 凡\n%chardef end\n",
        )
        .unwrap();
        let mut assoc: BTreeMap<String, String> = BTreeMap::new();
        assoc.insert("陳".to_string(), "生,太,列,舊,述,年,詞,情,放,皮,設,跡".to_string());
        assoc.insert(
            "我".to_string(),
            "哋,係,們,覺得,的,國,想,是,嘅,會,要,有,知,都,同,好,去,做,家".to_string(),
        );

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "test-v1031-31-32".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![simplex_cin],
            canned_messages_xml:
                "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-simplex-cin</string><key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array></dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Issue #31: After committing `陳` (both with AssociatedPhrase active and dismissed),
        //    read-only `snapshot()` MUST return empty `committed_text` and `beep == false`, while
        //    `repeat_last_commit` still preserves `last_committed` and consumes its own commit once.
        sess.handle_ov_key(&mut rt, b'n' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'l' as u32, 0, "");
        let commit_chen = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(commit_chen.committed_text, "陳");
        assert!(commit_chen.candidate_visible, "AssociatedPhrase must open after committing 陳");

        let snap_while_assoc = sess.snapshot(&rt, true);
        assert!(
            snap_while_assoc.committed_text.is_empty() && !snap_while_assoc.beep,
            "Read-only snapshot() while AssociatedPhrase is open must never replay 陳, got {:?}",
            snap_while_assoc.committed_text
        );
        assert!(snap_while_assoc.candidate_visible);

        let dismissed = sess
            .dismiss_associated_candidates_if_any(&rt)
            .expect("AssociatedPhrase must dismiss cleanly");
        assert!(dismissed.committed_text.is_empty() && !dismissed.candidate_visible && dismissed.state_changed);
        let snap_idle = sess.snapshot(&rt, false);
        assert!(snap_idle.committed_text.is_empty() && !snap_idle.beep);

        let repeated = sess.repeat_last_commit(&mut rt);
        assert_eq!(repeated.committed_text, "陳", "repeat_last_commit must still repeat 陳");
        assert!(
            sess.snapshot(&rt, false).committed_text.is_empty(),
            "snapshot() after repeat_last_commit must also be empty"
        );

        // 2. Issue #32 (Vertical layout): 1-press Up/Down AND bare Left/Right flip AssociatedPhrase pages;
        //    Shift+Left / Shift+Right are NOT claimed so editor text selection remains non-modal.
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        let assoc_open = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(assoc_open.committed_text, "我");
        assert!(assoc_open.candidate_visible && assoc_open.page_count >= 3 && assoc_open.current_page == 0);

        for &(kc, mods, expect_handled, expect_page) in &[
            (KEY_DOWN, 0u32, true, 1usize),
            (KEY_UP, 0u32, true, 0usize),
            (KEY_RIGHT, 0u32, true, 1usize),
            (KEY_RIGHT, 0u32, true, 2usize),
            (KEY_LEFT, 0u32, true, 1usize),
            (KEY_LEFT, 0u32, true, 0usize),
        ] {
            assert_eq!(
                sess.test_ov_key(&mut rt, kc, mods),
                expect_handled,
                "Vertical AssociatedPhrase test_ov_key mismatch for kc={kc} mods={mods}"
            );
            let st = sess.handle_ov_key(&mut rt, kc, mods, "");
            assert_eq!(st.handled, expect_handled);
            assert!(st.candidate_visible && st.current_page == expect_page && st.highlighted_candidate_index == 0);
        }

        // Shift+Left in vertical AssociatedPhrase must pass through (test_ov_key == false) and dismiss.
        assert!(!sess.test_ov_key(&mut rt, KEY_LEFT, MOD_SHIFT));
        let shift_left = sess.handle_ov_key(&mut rt, KEY_LEFT, MOD_SHIFT, "");
        assert!(!shift_left.handled && !shift_left.candidate_visible);

        // 3. Issue #32 (Horizontal layout): 1-press Up/Down still flip pages, while bare Left/Right dismiss.
        rt.appearance.horizontal_candidate_panel = true;
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        let assoc_h = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert!(assoc_h.candidate_visible && assoc_h.current_page == 0);
        assert!(sess.test_ov_key(&mut rt, KEY_DOWN, 0));
        let h_down = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert!(h_down.handled && h_down.candidate_visible && h_down.current_page == 1);
        assert!(sess.test_ov_key(&mut rt, KEY_UP, 0));
        let h_up = sess.handle_ov_key(&mut rt, KEY_UP, 0, "");
        assert!(h_up.handled && h_up.candidate_visible && h_up.current_page == 0);
        assert!(!sess.test_ov_key(&mut rt, KEY_RIGHT, 0));
        let h_right = sess.handle_ov_key(&mut rt, KEY_RIGHT, 0, "");
        assert!(!h_right.handled && !h_right.candidate_visible);

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1032_issue34_shift_toggle_raw_ascii_and_generic_shift_enter() {
        use std::collections::BTreeMap;
        use std::time::{SystemTime, UNIX_EPOCH};

        let stamp = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap()
            .as_nanos();
        let root = std::env::temp_dir().join(format!("keykey_v1032_issue34_{stamp}"));
        let data_dir = root.join("Data");
        let user_dir = root.join("User");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let q_ni = crate::mandarin::BopomofoSyllable::from_composed_string("ㄋㄧˇ")
            .absolute_order_string();
        let q_hao = crate::mandarin::BopomofoSyllable::from_composed_string("ㄏㄠˇ")
            .absolute_order_string();
        let q_wo = crate::mandarin::BopomofoSyllable::from_composed_string("ㄨㄛ")
            .absolute_order_string();
        let q_wo3 = crate::mandarin::BopomofoSyllable::from_composed_string("ㄨㄛˇ")
            .absolute_order_string();
        let q_he = crate::mandarin::BopomofoSyllable::from_composed_string("ㄏㄜ")
            .absolute_order_string();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@C:ngo".to_string(), vec![("我".to_string(), -1.2, 0.0)]);
        unigrams.insert("@C:dung".to_string(), vec![("東".to_string(), -1.2, 0.0)]);
        unigrams.insert("@C:aa".to_string(), vec![("亞".to_string(), -1.2, 0.0)]);
        unigrams.insert(
            "@C:dung-aa".to_string(),
            vec![("東亞".to_string(), -0.8, 0.0)],
        );
        unigrams.insert("@C:git".to_string(), vec![("結".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:heung".to_string(), vec![("香".to_string(), -1.1, 0.0)]);
        unigrams.insert("@C:foo".to_string(), vec![("苦".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:bar".to_string(), vec![("吧".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:xi".to_string(), vec![("思".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:an".to_string(), vec![("安".to_string(), -1.5, 0.0)]);
        unigrams.insert("_punctuation_<".to_string(), vec![("，".to_string(), -0.5, 0.0)]);
        unigrams.insert("_punctuation_>".to_string(), vec![("。".to_string(), -0.5, 0.0)]);
        unigrams.insert(q_ni.clone(), vec![("你".to_string(), -1.0, 0.0), ("擬".to_string(), -2.0, 0.0)]);
        unigrams.insert(q_hao.clone(), vec![("好".to_string(), -1.0, 0.0)]);
        unigrams.insert(q_wo.clone(), vec![("窩".to_string(), -1.0, 0.0), ("倭".to_string(), -2.0, 0.0)]);
        unigrams.insert(q_wo3.clone(), vec![("我".to_string(), -1.0, 0.0), ("婐".to_string(), -2.0, 0.0)]);
        unigrams.insert(q_he.clone(), vec![("喝".to_string(), -1.0, 0.0)]);

        let mut bpmf_fwd: BTreeMap<String, Vec<String>> = BTreeMap::new();
        bpmf_fwd.insert(q_ni, vec!["你".to_string(), "擬".to_string()]);
        bpmf_fwd.insert(q_hao, vec!["好".to_string()]);
        bpmf_fwd.insert(q_wo, vec!["窩".to_string(), "倭".to_string()]);
        bpmf_fwd.insert(q_wo3, vec!["我".to_string(), "婐".to_string()]);
        bpmf_fwd.insert(q_he, vec!["喝".to_string()]);

        let mut assoc: BTreeMap<String, String> = BTreeMap::new();
        assoc.insert("心".to_string(), "情,意,裡".to_string());

        let mut tc2sc_stage0: BTreeMap<String, String> = BTreeMap::new();
        tc2sc_stage0.insert("東".to_string(), "东".to_string());
        tc2sc_stage0.insert("亞".to_string(), "亚".to_string());

        let cj_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie\n%cname 倉頡三代\n%selkey 123456789\n%keyname begin\ng 土\ni 戈\nt 廿\np 心\n%keyname end\n%chardef begin\np 心\ngi 丟\ngit 結\n%chardef end\n",
        )
        .unwrap();
        let simplex_cin = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename Quick\n%cname 速成三代\n%selkey 123456789\n%keyname begin\ng 土\nn 弓\nl 中\n%keyname end\n%chardef begin\nnl 陳\nnl 陣\n%chardef end\n",
        )
        .unwrap();
        let relax_cin = CinTable::parse_str(
            "Generic-Relaxhk-cin",
            "%gen_inp\n%ename RelaxHK\n%cname 鬆馳耶魯\n%selkey 123456789\n%keyname begin\ng g\ni i\nt t\n%keyname end\n%chardef begin\ng 記\ngi 技\ngit 結\n%chardef end\n",
        )
        .unwrap();
        let stroke5_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename Stroke5\n%cname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\ns 丨\np 丿\nn 丶\nz 乙\nl ＊\n%keyname end\n%chardef begin\np 人\npn 入\npn 八\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "test-v1032-issue34".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd,
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0,
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj_cin, simplex_cin, relax_cin, stroke5_cin],
            canned_messages_xml:
                "<plist><dict><key>CannedMessages</key><array></array></dict></plist>".to_string(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), &klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>SmartCantonese</string>\
             <key>OneKeyTriggerKey</key><string>`</string>\
             <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\
             <key>CommitRawAsciiOnShiftToggle</key><string>true</string>\
             <key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\
             </dict></plist>\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>RomanizationScheme</key><string>Jyutping</string>\
             <key>ShiftKeyAlwaysCommitUppercaseCharacters</key><string>false</string>\
             </dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        assert!(rt.appearance.commit_raw_ascii_on_shift_toggle);
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. SmartCantonese unpinned: github, foo.bar, heungHk, xi'an
        for b in b"github" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "github");
        // Caller isolation: commit_direct_text MUST use residue_composing_text, never raw ASCII!
        sess.clear();
        for b in b"ngo" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let direct_punct = sess.commit_direct_text(&mut rt, "，");
        assert_eq!(direct_punct.committed_text, "我，");

        sess.clear();
        for b in b"foo.bar" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "foo.bar");

        sess.clear();
        for b in b"heung" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'H' as u32, MOD_SHIFT, "");
        sess.handle_ov_key(&mut rt, b'k' as u32, 0, "");
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "heungHk");

        sess.clear();
        for b in b"xi'an" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "xi'an");

        // 2. SmartCantonese pinned prefix + unpinned tail: `我` + `github.com` -> `我github.com`,
        //    and `我` + `,` + `github.com` -> `我，github.com`.
        sess.clear();
        for b in b"ngog" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        // Pin leading `我` (cand #1 on `ngo`, leaving incomplete `g` unpinned)
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert!(sess.is_composing(), "Pinning 我 with trailing incomplete g must keep composition active");
        for b in b"ithub.com" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "我github.com");

        sess.clear();
        for b in b"ngo," {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        // Move left onto `ngo` and pin `我`, then return to end and append `github.com`
        sess.handle_ov_key(&mut rt, KEY_LEFT, 0, "");
        sess.handle_ov_key(&mut rt, KEY_LEFT, 0, "");
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_END, 0, "");
        for b in b"github.com" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "我，github.com");

        // 3. SmartCantonese TC2SC enabled: pinned `東亞` + unpinned `git` -> `东亚git`
        rt.set_simplified_chinese_enabled(true);
        sess.clear();
        for b in b"dungaag" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        for b in b"it" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "东亚git");
        rt.set_simplified_chinese_enabled(false);

        // 4. Generic (.cin): Cangjie, Quick (1-key & 2-key panel), RelaxHK live compose,
        //    plus always-on Shift+Enter parity with test_ov_key bijection.
        assert!(rt.set_primary_input_method("Generic-cj-cin"));
        sess.clear();
        for b in b"git" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "git");
        assert!(sess.residue_composing_text(&rt).is_empty(), "HNG-6 invariant preserved");
        assert!(sess.test_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT));
        let cj_shift_enter = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert!(cj_shift_enter.handled && cj_shift_enter.committed_text == "git" && !sess.is_composing());

        assert!(rt.set_primary_input_method("Generic-simplex-cin"));
        sess.clear();
        sess.handle_ov_key(&mut rt, b'g' as u32, 0, "");
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "g");
        sess.clear();
        sess.handle_ov_key(&mut rt, b'n' as u32, 0, "");
        let quick_panel = sess.handle_ov_key(&mut rt, b'l' as u32, 0, "");
        assert!(quick_panel.candidate_visible);
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "nl");
        assert!(sess.test_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT));
        let quick_shift_enter = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert!(
            quick_shift_enter.handled
                && quick_shift_enter.committed_text == "nl"
                && !quick_shift_enter.candidate_visible
                && !sess.is_composing()
        );

        assert!(rt.set_primary_input_method("Generic-Relaxhk-cin"));
        sess.clear();
        for b in b"git" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "git");
        assert!(sess.test_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT));
        let relax_shift_enter = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert!(relax_shift_enter.handled && relax_shift_enter.committed_text == "git");

        // 5. SmartMandarin & TraditionalMandarin: consonant-overwrite `git`, backspace-to-empty,
        //    multi-syllable `su3cl3`, pinned `你` + `git`, and Traditional open candidate panel.
        assert!(rt.set_primary_input_method("SmartMandarin"));
        sess.clear();
        for b in b"git" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "git");
        // Backspace Bopomofo to empty must leave zero phantom raw_keys
        sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(!sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "");

        for b in b"su3cl3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "su3cl3");

        // Pin `你` (`su3`), then type `git` -> `你git`
        sess.clear();
        for b in b"su3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        for b in b"git" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "你git");

        assert!(rt.set_primary_input_method("TraditionalMandarin"));
        sess.clear();
        for b in b"su3" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.is_candidate_visible());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "su3");

        // 5b. Tone-1 KEY_SPACE raw-space preservation (SmartMandarin Standard & HanyuPinyin + TraditionalMandarin):
        assert!(rt.set_primary_input_method("SmartMandarin"));
        sess.clear();
        sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        for b in b"there" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "ji there");

        // Invalid Tone-1 syllable + Space clears cleanly with zero leftover space
        sess.clear();
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        let bad_tone1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(bad_tone1.beep && !sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "");

        // Non-Space implicit finalization (`ji` + Shift+'A') must NOT add a phantom space
        sess.clear();
        sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert!(sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "jiA");

        // SmartMandarin HanyuPinyin layout: `he ` + `there` -> `he there`
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>KeyboardLayout</key><string>HanyuPinyin</string>\
             </dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.clear();
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'e' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        for b in b"there" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "he there");
        let _ = fs::remove_file(user_dir.join("com.keykeywin.KeyKey.SmartMandarin.plist"));
        rt.check_and_reload_config_if_needed(true, false);

        // TraditionalMandarin Tone-1 KEY_SPACE opens CandidateState::Traditional -> Shift rescues `"ji "`,
        // while Backspace dismissal restores pristine `"ji"` so pressing `'3'` yields `"ji3"` (never `"ji 3"`).
        assert!(rt.set_primary_input_method("TraditionalMandarin"));
        sess.clear();
        sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(sess.is_candidate_visible() && sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "ji ");
        sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(!sess.is_candidate_visible() && sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "ji");
        sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
        assert!(sess.is_candidate_visible() && sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "ji3");

        // 5c. Generic-stroke5-cin physical Numpad raw keys (`UseNumpadStrokeKeys=true`) vs main-keyboard UIOJKL:
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-stroke5-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>UseNumpadStrokeKeys</key><string>true</string>\
             <key>UseUiojklStrokeKeys</key><string>true</string>\
             <key>ComposeWhileTyping</key><string>true</string>\
             </dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.clear();
        sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        let np_snap = sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        assert!(sess.is_composing() && np_snap.candidate_visible);
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "94");
        // Lock live_compose=false with Numpad '0': physical `"94"` still wins over normalized `query_key` `"pn"`
        sess.handle_ov_key(&mut rt, b'0' as u32, MOD_NUMLOCK, "");
        assert!(sess.is_candidate_visible());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "94");
        assert!(sess.test_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT));
        let np_shift_enter = sess.handle_ov_key(&mut rt, KEY_RETURN, MOD_SHIFT, "");
        assert!(
            np_shift_enter.handled
                && np_shift_enter.committed_text == "94"
                && !sess.is_composing()
        );
        // Numpad '.' backspace pops both generic_keys and generic_raw_keys in lockstep
        sess.handle_ov_key(&mut rt, b'9' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'4' as u32, MOD_NUMLOCK, "");
        sess.handle_ov_key(&mut rt, b'.' as u32, MOD_NUMLOCK, "");
        assert!(sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "9");
        // Main-keyboard UseUiojklStrokeKeys (`numlock == false`) keeps literal `'o'`, `'j'`
        sess.clear();
        sess.handle_ov_key(&mut rt, b'o' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'j' as u32, 0, "");
        assert!(sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "oj");

        // 6. Special modes (explicit internal state-precondition assertions before output checks):
        //    CandidateState::Associated, one_key_mode (`` `c `` and `` `=1+2 ``), and eval_mode (Ctrl+9 `1+2`)
        assert!(rt.set_primary_input_method("Generic-cj-cin"));
        sess.clear();
        sess.handle_ov_key(&mut rt, b'p' as u32, 0, "");
        let assoc_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(assoc_commit.committed_text, "心");
        assert!(assoc_commit.candidate_visible && !sess.is_composing());
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "");

        sess.clear();
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'c' as u32, 0, "");
        assert!(sess.one_key_mode && !sess.eval_mode);
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "");

        sess.clear();
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"=1+2" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.one_key_mode && !sess.eval_mode);
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "");

        sess.clear();
        sess.handle_ov_key(&mut rt, b'9' as u32, MOD_CTRL, "");
        assert!(sess.eval_mode && !sess.one_key_mode);
        for b in b"1+2" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "1+2");
        assert_eq!(sess.residue_composing_text(&rt), "1+2");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1034_hanyu_pinyin_edb_orthodox_workflow() {
        let root = std::env::temp_dir().join(format!("kk_v1034_pinyin_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "_punctuation_list".to_string(),
            vec![("，".to_string(), -1.0, 0.0), ("。".to_string(), -1.1, 0.0)],
        );
        // Built-in EDB orthodox Pinyin fixtures
        for (k, items) in [
            ("@P:ni", vec![("你", -1.0), ("擬", -2.5)]),
            ("@PT:ni3", vec![("你", -1.0), ("擬", -2.5)]),
            ("@P:hao", vec![("好", -1.0), ("號", -2.0)]),
            ("@PT:hao3", vec![("好", -1.0)]),
            ("@PT:hao4", vec![("號", -2.0)]),
            ("@P:ni-hao", vec![("你好", -0.8)]),
            ("@P:nv", vec![("女", -1.0)]),
            ("@PT:nv3", vec![("女", -1.0)]),
            ("@P:lv", vec![("綠", -1.0), ("旅", -1.3)]),
            ("@PT:lv4", vec![("綠", -1.0)]),
            ("@PT:lv3", vec![("旅", -1.3)]),
            ("@P:nve", vec![("虐", -1.2)]),
            ("@P:lve", vec![("略", -1.1)]),
            ("@P:ju", vec![("居", -1.2), ("舉", -1.4)]),
            ("@P:qu", vec![("去", -1.0), ("區", -1.3)]),
            ("@P:xu", vec![("需", -1.2)]),
            ("@P:yu", vec![("魚", -1.2), ("雨", -1.3)]),
            ("@P:xi", vec![("西", -1.2), ("習", -1.3)]),
            ("@P:an", vec![("安", -1.1)]),
            ("@P:xi-an", vec![("西安", -0.9)]),
            ("@P:xian", vec![("先", -1.0), ("線", -1.1)]),
            ("@P:dao", vec![("道", -1.2), ("到", -1.0), ("倒", -1.5), ("刀", -1.6)]),
            ("@PT:dao1", vec![("刀", -1.6)]),
            ("@PT:dao3", vec![("倒", -1.5)]),
            ("@PT:dao4", vec![("到", -1.0), ("道", -1.2)]),
            ("@P:yi", vec![("一", -0.9), ("以", -1.1)]),
            ("@PT:yi1", vec![("一", -0.9)]),
            ("@PT:yi2", vec![("一", -1.0), ("移", -1.4)]),
            ("@PT:yi4", vec![("一", -1.0), ("意", -1.2)]),
            ("@P:bu", vec![("不", -0.9), ("步", -1.5)]),
            ("@PT:bu2", vec![("不", -1.0)]),
            ("@PT:bu4", vec![("不", -0.9), ("步", -1.5)]),
            ("@P:wei-sheng", vec![("衞生", -0.9)]),
            ("@P:mian-bao", vec![("麪包", -0.9)]),
            ("@P:la-ji", vec![("垃圾", -0.9)]),
            ("@P:zhi", vec![("知", -1.0), ("之", -1.1)]),
            ("@P:zi", vec![("字", -1.0)]),
            ("@PR:女", vec![("nǚ", 0.0)]),
            ("@PR:衞", vec![("wèi", 0.0)]),
            ("@PR:西", vec![("xī", 0.0)]),
            ("@C:ngo", vec![("我", -1.0)]),
        ] {
            unigrams.insert(
                k.to_string(),
                items
                    .into_iter()
                    .map(|(w, s)| (w.to_string(), s, 0.0))
                    .collect(),
            );
        }

        let system_cins = vec![
            CinTable::parse_str("Generic-Relaxhk-cin", "%gen_inp\n%ename RelaxHK\n%selkey 123456789\n%keyname begin\na a\n%keyname end\n%chardef begin\na 啊\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-NewYale-cin", "%gen_inp\n%ename NewYale\n%selkey 123456789\n%keyname begin\na a\n%keyname end\n%chardef begin\na 啊\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-simplex-cin", "%gen_inp\n%ename Quick3\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-cj-cin", "%gen_inp\n%ename CJ3\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-simplex5-hk-cin", "%gen_inp\n%ename Quick5\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-cj5-hk-cin", "%gen_inp\n%ename CJ5\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n").unwrap(),
            CinTable::parse_str("Generic-stroke5-cin", "%gen_inp\n%ename Stroke5\n%selkey 123456789\n%keyname begin\nh 一\n%keyname end\n%chardef begin\nh 一\n%chardef end\n").unwrap(),
        ];

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.34-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins,
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        // 1. Default PrimaryInputMethod remains untouched SmartCantonese (NewYale),
        //    and HanyuPinyin sits right after Generic-stroke5-cin in available_input_methods.
        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        assert_eq!(rt.primary_input_method(), "SmartCantonese");
        let ims = rt.available_input_methods();
        assert_eq!(ims.len(), 12);
        let expected_ids = [
            "SmartCantonese",
            "BlendedMixed",
            "Generic-NewYale-cin",
            "Generic-Relaxhk-cin",
            "Generic-simplex-cin",
            "Generic-cj-cin",
            "Generic-simplex5-hk-cin",
            "Generic-cj5-hk-cin",
            "Generic-stroke5-cin",
            "HanyuPinyin",
            "SmartMandarin",
            "TraditionalMandarin",
        ];
        for (idx, exp_id) in expected_ids.iter().enumerate() {
            assert_eq!(ims[idx].identifier, *exp_id, "IM slot {idx} mismatch");
        }
        assert_eq!(ims[9].localized_name, "漢語拼音");

        assert!(rt.set_primary_input_method("HanyuPinyin"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 2. Strict 《漢語拼音方案》 orthography: nv/lv/nve/lve valid; jv/qv/xv/yv and nh (簡拼) rejected!
        for b in b"nv" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let nv_snap = sess.snapshot(&rt, false);
        assert_eq!(nv_snap.candidates.first().map(|s| s.as_str()), Some("女"));
        assert!(nv_snap.composing_text.contains('ü'));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        for bad in ["jv", "qv", "xv", "yv", "nh"] {
            sess.clear();
            let mut rejected = false;
            for b in bad.bytes() {
                let s = sess.handle_ov_key(&mut rt, b as u32, 0, "");
                if s.beep {
                    rejected = true;
                }
            }
            assert!(rejected, "non-orthodox spelling `{bad}` must be rejected with beep");
        }
        sess.clear();

        // Zero Cantonese-accent fuzzy merger: `zi` must NOT surface `知` (`zhi`).
        for b in b"zi" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let zi_snap = sess.snapshot(&rt, false);
        assert!(zi_snap.candidates.contains(&"字".to_string()));
        assert!(!zi_snap.candidates.contains(&"知".to_string()));
        sess.clear();

        // 3. `'` 隔音符號: `xi'an` -> `西安` vs `xian` -> `先`
        for b in b"xi'an" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let xian_sep = sess.snapshot(&rt, false);
        assert_eq!(xian_sep.candidates.first().map(|s| s.as_str()), Some("西安"));
        let xian_commit = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(xian_commit.committed_text, "西安");

        for b in b"xian" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let xian_single = sess.snapshot(&rt, false);
        assert_eq!(xian_single.candidates.first().map(|s| s.as_str()), Some("先"));
        sess.clear();

        // 4. Progressive prefix commit: `nihaoweisheng` -> select `你好` (prefix 2 syls) -> `weisheng` stays live!
        for b in b"nihaoweisheng" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let pref_commit = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(pref_commit.committed_text, "你好");
        assert!(sess.is_composing());
        let rem_snap = sess.snapshot(&rt, false);
        assert_eq!(rem_snap.candidates.first().map(|s| s.as_str()), Some("衞生"));
        let rem_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(rem_commit.committed_text, "衞生");
        assert!(!sess.is_composing());

        // 4b. Punctuation auto-commit resolves FULL buffer without discarding unconsumed suffix (`nihaoweisheng` + `,` -> `你好衞生，`)
        for b in b"nihaoweisheng" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let punct_full = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        assert_eq!(punct_full.committed_text, "你好衞生，");
        assert!(!sess.is_composing());

        // 4c. `hng` incremental typing & `ế`/`ề` diacritic roundtrip
        let mut hng_c = HanyuPinyinComposer::new();
        assert!(hng_c.push_letter('h') && hng_c.push_letter('n') && hng_c.push_letter('g'));
        assert_eq!(pinyin::parse_pinyin_syllable_diacritic("ế", false), Some(("eh", Some(2))));
        assert_eq!(pinyin::parse_pinyin_syllable_diacritic("ề", false), Some(("eh", Some(4))));

        // 5. Tab tone cycling on `dao`: cycles tone 1 (`刀`) -> 2 -> 3 (`倒`) -> 4 (`到`/`道`) -> 5 -> all
        for b in b"dao" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let t1 = sess.handle_ov_key(&mut rt, KEY_TAB, 0, "");
        assert_eq!(t1.candidates, vec!["刀"]);
        sess.handle_ov_key(&mut rt, KEY_TAB, 0, ""); // tone 2
        let t3 = sess.handle_ov_key(&mut rt, KEY_TAB, 0, ""); // tone 3
        assert_eq!(t3.candidates, vec!["倒"]);
        let t4 = sess.handle_ov_key(&mut rt, KEY_TAB, 0, ""); // tone 4
        assert_eq!(t4.candidates.first().map(|s| s.as_str()), Some("到"));
        sess.clear();

        // 6. HK corner quotes `[` / `]` -> `「` / `」`, `{` / `}` -> `『` / `』`
        assert_eq!(sess.handle_ov_key(&mut rt, b'[' as u32, 0, "").committed_text, "「");
        assert_eq!(sess.handle_ov_key(&mut rt, b']' as u32, 0, "").committed_text, "」");
        assert_eq!(sess.handle_ov_key(&mut rt, b'{' as u32, MOD_SHIFT, "").committed_text, "『");
        assert_eq!(sess.handle_ov_key(&mut rt, b'}' as u32, MOD_SHIFT, "").committed_text, "』");

        // 7. Shift raw-ASCII rescue while composing
        for b in b"mianbao" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.shift_toggle_raw_ascii_text(&rt), "mianbao");
        sess.clear();

        // 8. Opt-in AllowNumericToneInput: `dao4`, `yi2`, `bu2`, `·` masking, Numpad `1` selection
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.HanyuPinyin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>AllowNumericToneInput</key><string>true</string>\
             </dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        for b in b"dao" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        // While AllowNumericToneInput is ON and trailing syllable is untoned, `1..5` are masked as `·`
        let masked = sess.snapshot(&rt, false);
        let masked_sel: String = masked.selection_keys.iter().collect();
        assert_eq!(masked_sel, "····", "got sel={masked_sel:?}");
        let dao4 = sess.handle_ov_key(&mut rt, b'4' as u32, 0, "");
        assert_eq!(dao4.candidates.first().map(|s| s.as_str()), Some("到"));
        let dao4_sel: String = dao4.selection_keys.iter().collect();
        assert_eq!(dao4_sel, "12");
        // Numpad `1` selects even while tones are active!
        let np1 = sess.handle_ov_key(&mut rt, b'1' as u32, MOD_NUMLOCK, "");
        assert_eq!(np1.committed_text, "到");

        // Textbook tone sandhi `yi2` -> `一`, `bu2` -> `不`
        for (seq, expected) in [("yi2", "一"), ("bu2", "不")] {
            for b in seq.bytes() {
                sess.handle_ov_key(&mut rt, b as u32, 0, "");
            }
            let c = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
            assert_eq!(c.committed_text, expected);
        }

        // 9. ReverseLookup (`@PR:` -> `ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin`) & OneKey `` `p ``
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>SmartCantonese</string>\
             <key>OneKeyTriggerKey</key><string>`</string>\
             <key>ActivatedAroundFilters</key><array><string>ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin</string></array>\
             </dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, false);
        sess.activate(&mut rt);
        // OneKey `` `p `` looks up Hanyu Pinyin inline from SmartCantonese and triggers ReverseLookup!
        sess.handle_ov_key(&mut rt, b'`' as u32, 0, "");
        for b in b"pnv" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.one_key_mode);
        let ok_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(ok_commit.committed_text, "女");
        assert!(
            ok_commit.tool_tip_text.contains("nǚ"),
            "ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin must display diacritic pinyin, got: {:?}",
            ok_commit.tool_tip_text
        );
        assert!(!sess.one_key_mode);

        // 10. Phrase Editor `pinyin:` custom phrase `@P:` + `@PT:` + `@PINYIN:<char>` lookup
        let db_path = rt.user_phrase_db_path();
        let readings = user_db::phrase_get_readings_for_char(&db_dir.join("KeyKey.db"), "@PINYIN:衞");
        assert!(readings.iter().any(|r| r == "wèi"), "got readings={readings:?}");
        assert!(user_db::phrase_add_or_update(
            &db_path,
            "香江",
            "pinyin:xiang1 jiang1"
        ));
        rt.check_and_reload_config_if_needed(true, true);
        assert!(rt.set_primary_input_method("HanyuPinyin"));
        sess.activate(&mut rt);
        for b in b"xiangjiang" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let user_cand = sess.snapshot(&rt, false);
        assert!(
            user_cand.candidates.contains(&"香江".to_string()),
            "custom pinyin phrase must appear in untoned lookup: {:?}",
            user_cand.candidates
        );

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1035_blended_mixed_and_global_english_translation() {
        let root = std::env::temp_dir().join(format!(
            "keykey_v1035_blended_en_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@C:go".to_string(), vec![("個".to_string(), -1.5, 0.0), ("\u{20000}".to_string(), -1.55, 0.0), ("𨋢".to_string(), -1.6, 0.0)]);
        unigrams.insert("@C:dou".to_string(), vec![("都".to_string(), -1.4, 0.0), ("到".to_string(), -1.6, 0.0)]);
        unigrams.insert("@CI:tlw".to_string(), vec![("銅鑼灣\ttung-lo-waan".to_string(), -1.8, 0.0)]);
        unigrams.insert("@CI:szl".to_string(), vec![("寫字樓\tse-zi-lau".to_string(), -1.7, 0.0)]);
        unigrams.insert("@CI:tlwhdsmc".to_string(), vec![("跳落黃河都洗唔清\ttiu-lok-wong-ho-dou-sai-m-cing".to_string(), -2.9, 0.0)]);
        unigrams.insert("@P:wo".to_string(), vec![("我".to_string(), -1.3, 0.0)]);
        unigrams.insert("@E:but".to_string(), vec![("但係".to_string(), -1.1, 0.0), ("不過".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:sometimes".to_string(), vec![("有時".to_string(), -1.1, 0.0), ("間唔中".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:forget".to_string(), vec![("唔記得".to_string(), -1.1, 0.0), ("忘記".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:you".to_string(), vec![("你".to_string(), -1.1, 0.0), ("你哋".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:meeting".to_string(), vec![("開會".to_string(), -1.1, 0.0), ("會議".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:go".to_string(), vec![("去".to_string(), -1.1, 0.0)]);
        unigrams.insert("su3".to_string(), vec![("你".to_string(), -1.2, 0.0)]);

        let cj3 = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename cj\n%cname 倉頡三代\n%selkey 123456789\n%keyname begin\na 日\nb 月\nc 金\nd 木\ne 水\nf 火\ng 土\nh 竹\ni 戈\nj 十\nk 大\nl 中\nm 一\nn 弓\no 人\np 心\nq 手\nr 口\ns 尸\nt 廿\nu 山\nv 女\nw 田\nx 難\ny 卜\nz 重\n%keyname end\n%chardef begin\ntlw 團\nyou 炎\ndllmi 蠶\ndllma \u{20000}\n%chardef end\n",
        )
        .unwrap();
        let cj5 = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename cj5\n%cname 倉頡五代（香港）\n%selkey 123456789\n%keyname begin\na 日\nb 月\nd 木\nl 中\nt 廿\nv 女\nw 田\n%keyname end\n%chardef begin\ndllv 樓\n%chardef end\n",
        )
        .unwrap();
        let q3 = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename simplex\n%cname 速成三代\n%selkey 123456789\n%keyname begin\nb 月\nu 山\n%keyname end\n%chardef begin\nbu 貝\nbu 貶\n%chardef end\n",
        )
        .unwrap();
        let st5 = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename stroke5\n%cname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\ns 丨\np 丿\nn 丶\nz 乙\n%keyname end\n%chardef begin\nh 一\n%chardef end\n",
        )
        .unwrap();
        let bpmf = CinTable::parse_str(
            "Mandarin-bpmf-cin",
            "%gen_inp\n%ename bpmf\n%cname 注音\n%selkey 123456789\n%keyname begin\ns ㄋ\nu ㄧ\n3 ˇ\n%keyname end\n%chardef begin\nsu3 你\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.35-win11-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj3, cj5, q3, st5, bpmf],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        assert!(!rt.is_english_translation_enabled());

        // --- Mode 1: BlendedMixed ---
        assert!(rt.set_primary_input_method(BLENDED_MIXED_ID));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1a. Exact Cangjie #1 locked + @CI: Cantonese acronym #2 + dual preedit + annotations
        for b in b"tlw" {
            assert!(sess.test_ov_key(&mut rt, *b as u32, 0));
            let s = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            assert!(s.handled);
        }
        let tlw_snap = sess.snapshot(&rt, false);
        assert_eq!(tlw_snap.composing_text, "廿中田");
        assert_eq!(tlw_snap.candidate_header, "tlw");
        assert_eq!(tlw_snap.candidates[0], "團");
        assert_eq!(tlw_snap.candidate_annotations[0], "tlw · 倉");
        assert_eq!(tlw_snap.candidates[1], "銅鑼灣");
        assert_eq!(tlw_snap.candidate_annotations[1], "tlw · 粵");
        // Space commits #1 Cangjie blindly
        let cj_commit = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(cj_commit.committed_text, "團");

        // Pressing 2 picks Cantonese acronym `銅鑼灣`
        for b in b"tlw" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let canto_commit = sess.handle_ov_key(&mut rt, b'2' as u32, 0, "");
        assert_eq!(canto_commit.committed_text, "銅鑼灣");

        // 1b. Cangjie prefix completion (`dllm` -> `蠶` `dllmi (+戈) · 倉`, filtering out non-HKSCS Ext-B `𠀀`)
        //     and Cantonese single-syllable `go` filtering out non-HKSCS `𠀀` while keeping HKSCS `𨋢`.
        for b in b"dllm" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let dllm_snap = sess.snapshot(&rt, false);
        assert_eq!(dllm_snap.candidates[0], "蠶");
        assert_eq!(dllm_snap.candidate_annotations[0], "dllmi (+戈) · 倉");
        assert!(!dllm_snap.candidates.iter().any(|c| c == "\u{20000}"));
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "蠶");

        for b in b"go" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let go_blended_snap = sess.snapshot(&rt, false);
        assert!(!go_blended_snap.candidates.iter().any(|c| c == "\u{20000}"));
        assert!(go_blended_snap.candidates.iter().any(|c| c == "個"));
        assert!(go_blended_snap.candidates.iter().any(|c| c == "𨋢"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 1c. English -> Cantonese (`but` -> `但係`/`不過`, `sometimes` > 5 letters -> Latin preedit + `有時`)
        for b in b"but" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let but_snap = sess.snapshot(&rt, false);
        assert_eq!(but_snap.composing_text, "but");
        assert_eq!(but_snap.candidates[0], "但係");
        assert_eq!(but_snap.candidate_annotations[0], "but · 英譯");
        assert_eq!(but_snap.candidates[1], "不過");
        assert_eq!(sess.handle_ov_key(&mut rt, b'2' as u32, 0, "").committed_text, "不過");

        for b in b"sometimes" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let some_snap = sess.snapshot(&rt, false);
        assert_eq!(some_snap.composing_text, "sometimes");
        assert_eq!(some_snap.candidates[0], "有時");
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "有時");

        // 1d. Enter commits literal English (`meeting` -> `"meeting"`)
        for b in b"meeting" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let lit_commit = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(lit_commit.committed_text, "meeting");

        // 1e. BlendedMixed CangjieGeneration="5" switches cleanly to CJ5 HK (`dllv` -> `樓`)
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.BlendedMixed.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>CangjieGeneration</key><string>5</string></dict></plist>",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        for b in b"dllv" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "樓");

        // --- Mode 2: Global EnableEnglishTranslation = true ---
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-cj-cin</string><key>EnableEnglishTranslation</key><string>true</string></dict></plist>",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        assert!(rt.is_english_translation_enabled());
        sess.activate(&mut rt);

        // 2a. Cangjie 3 with EnableEnglishTranslation=true: `sometimes` (9 letters) -> `有時`
        for b in b"sometimes" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let cj_en_snap = sess.snapshot(&rt, false);
        assert_eq!(cj_en_snap.composing_text, "sometimes");
        assert_eq!(cj_en_snap.candidates[0], "有時");
        assert_eq!(cj_en_snap.candidate_annotations[0], "sometimes · 英譯");
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "有時");

        // 2b. Quick 3 (`Generic-simplex-cin`) 3rd-letter extension: `b-u` opens Quick (`貝`,`貶`), `t` extends to `but` -> `但係`
        assert!(rt.set_primary_input_method("Generic-simplex-cin"));
        sess.activate(&mut rt);
        sess.handle_ov_key(&mut rt, b'b' as u32, 0, "");
        let q2 = sess.handle_ov_key(&mut rt, b'u' as u32, 0, "");
        assert_eq!(q2.candidates[0], "貝");
        let q3_ext = sess.handle_ov_key(&mut rt, b't' as u32, 0, "");
        assert_eq!(q3_ext.composing_text, "but");
        assert_eq!(q3_ext.candidates[0], "但係");
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "但係");

        // 2c. Stroke5 (`Generic-stroke5-cin`) non-stroke English word: `forget` -> `唔記得`
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.activate(&mut rt);
        for b in b"forget" {
            assert!(sess.test_ov_key(&mut rt, *b as u32, 0));
            let s = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            assert!(s.handled);
        }
        let st_snap = sess.snapshot(&rt, false);
        assert_eq!(st_snap.candidates[0], "唔記得");
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "唔記得");

        // 2d. SmartCantonese: `go` (len=2) stays pure Cantonese; `forget` transitions into English fallback -> `唔記得`
        assert!(rt.set_primary_input_method("SmartCantonese"));
        sess.activate(&mut rt);
        for b in b"go" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let go_snap = sess.snapshot(&rt, false);
        assert_eq!(go_snap.candidates[0], "個");
        assert!(go_snap.candidate_annotations.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        for b in b"forget" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let canto_en_snap = sess.snapshot(&rt, false);
        assert_eq!(canto_en_snap.composing_text, "forget");
        assert_eq!(canto_en_snap.candidates[0], "唔記得");
        assert_eq!(canto_en_snap.candidate_annotations[0], "forget · 英譯");
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "唔記得");

        // 2e. HanyuPinyin:
        //     - `but` (valid Pinyin prefix `bu t`) appends `@E:but` via `extra_en` -> `但係`
        //     - `forget` (rejected by strict Pinyin) transitions seamlessly into `english_fallback_keys` -> `唔記得`
        assert!(rt.set_primary_input_method("HanyuPinyin"));
        sess.activate(&mut rt);
        for b in b"but" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let py_but_snap = sess.snapshot(&rt, false);
        assert_eq!(py_but_snap.composing_text, "bu t");
        assert_eq!(py_but_snap.candidates[0], "但係");
        assert_eq!(py_but_snap.candidate_annotations[0], "but · 英譯");
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "但係");

        for b in b"forget" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let py_en_snap = sess.snapshot(&rt, false);
        assert_eq!(py_en_snap.composing_text, "forget");
        assert_eq!(py_en_snap.candidates[0], "唔記得");
        assert_eq!(py_en_snap.candidate_annotations[0], "forget · 英譯");
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "唔記得");

        // 2f. Custom `英 => 粵` override file (UTF-8 + UTF-16LE BOM + hot reload + clear)
        let custom_en_path = user_dir.join(CUSTOM_ENGLISH_FILENAME);
        fs::write(&custom_en_path, "# custom\nbut\t點都好,但係\nfoobar=測試詞\n").unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        let hits = rt.lookup_english_translation_candidates("but", false, 8);
        assert_eq!(hits[0].0, "點都好");
        let fb_hits = rt.lookup_english_translation_candidates("foobar", false, 8);
        assert_eq!(fb_hits[0].0, "測試詞");

        // UTF-16LE BOM decoding test
        let u16_str = "alpha\t自訂甲\r\n";
        let mut u16_bytes = vec![0xFFu8, 0xFEu8];
        for cu in u16_str.encode_utf16() {
            u16_bytes.extend_from_slice(&cu.to_le_bytes());
        }
        let parsed_u16 = parse_custom_english_translation_bytes(&u16_bytes).unwrap();
        assert_eq!(parsed_u16.get("alpha").unwrap(), &vec!["自訂甲".to_string()]);

        // Delete custom file -> hot reload restores built-in #1 (`但係`)
        fs::remove_file(&custom_en_path).unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        let restored = rt.lookup_english_translation_candidates("but", false, 8);
        assert_eq!(restored[0].0, "但係");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1035_coderabbit_hardening_and_unknown_im_preserve() {
        let root = std::env::temp_dir().join(format!(
            "keykey_v1035_hardening_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@C:ngo".to_string(), vec![("我".to_string(), -1.2, 0.0)]);
        unigrams.insert("@C:fo".to_string(), vec![("火".to_string(), -1.3, 0.0)]);
        unigrams.insert("@C:ge".to_string(), vec![("嘅".to_string(), -1.3, 0.0)]);
        unigrams.insert("@C:get".to_string(), vec![("吉".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:mi".to_string(), vec![("尾".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:ting".to_string(), vec![("停".to_string(), -1.5, 0.0)]);
        unigrams.insert("@C:long".to_string(), vec![("浪".to_string(), -1.3, 0.0)]);
        unigrams.insert("@C:hoeng".to_string(), vec![("香".to_string(), -1.2, 0.0)]);
        unigrams.insert("@C:gong".to_string(), vec![("港".to_string(), -1.2, 0.0)]);
        unigrams.insert("@C:hoeng gong".to_string(), vec![("香港".to_string(), -0.9, 0.0)]);
        // Two `@CI:` entries: `lh` exact vs `nh` lazy l->n
        unigrams.insert("@CI:nh".to_string(), vec![("你好\tnei5 hou2".to_string(), -2.0, 0.0)]);
        unigrams.insert("@CI:lh".to_string(), vec![("離去\tlei4 heoi3".to_string(), -2.0, 0.0)]);
        // Non-Big5 Plane-2 HKSCS char `𨋢` vs Big5 `電梯`
        unigrams.insert("@CI:dt".to_string(), vec![("𨋢\tlip1".to_string(), -1.5, 0.0), ("電梯\tdin6 tai1".to_string(), -2.5, 0.0)]);
        unigrams.insert(
            "@E:lift".to_string(),
            vec![("𨋢".to_string(), -1.0, 0.0), ("電梯".to_string(), -1.4, 0.0)],
        );
        unigrams.insert(
            "@E:forget".to_string(),
            vec![("唔記得".to_string(), -1.0, 0.0)],
        );
        unigrams.insert(
            "@E:meeting".to_string(),
            vec![("開會".to_string(), -1.0, 0.0)],
        );
        unigrams.insert(
            "@E:long".to_string(),
            vec![("長".to_string(), -1.0, 0.0)],
        );

        let cj_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename cj\n%cname 倉頡\n%selkey 123456789\n%keyname begin\na 日\nb 月\nc 金\nd 木\nh 竹\ni 戈\nq 手\n%keyname end\n%chardef begin\nhqi 我\nhq 拆\naa 昌\n%chardef end\n",
        )
        .unwrap();
        let st5_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename stroke5\n%cname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\ns 丨\np 丿\nn 丶\nz 乙\n%keyname end\n%chardef begin\npn 八\n%chardef end\n",
        )
        .unwrap();

        let bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.35-hardening-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj_cin, st5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), bytes).unwrap();

        // 1. Unknown forward-version PrimaryInputMethod falls back in-memory without overwriting disk plist
        let loader_path = user_dir.join("com.keykeywin.KeyKey.plist");
        fs::write(
            &loader_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>FutureImV1036</string>\
             <key>EnableEnglishTranslation</key><string>true</string>\
             </dict></plist>\n",
        )
        .unwrap();
        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        assert_eq!(rt.primary_input_method(), "SmartCantonese");
        let on_disk = fs::read_to_string(&loader_path).unwrap();
        assert!(
            on_disk.contains("<string>FutureImV1036</string>"),
            "unknown forward-version IM must not be overwritten on disk"
        );

        // 2. CodeRabbit #5: cantonese acronym onset_pen penalizes lazy onset (`lh` exact beats `nh` lazy l->n)
        let acro = cantonese::lookup_cantonese_acronym_phrases(
            CantoneseScheme::NewYale,
            true,
            &rt.lexicon,
            "lh",
            8,
        );
        assert!(acro.len() >= 2 && acro[0].0 == "離去" && acro[0].1 > acro[1].1);

        // 3. CodeRabbit #2: SmartCantonese NewYale `or` -> `我` is not hijacked even with custom `or` EN entry
        let custom_en_path = user_dir.join(CUSTOM_ENGLISH_FILENAME);
        fs::write(&custom_en_path, "or\t或者\n").unwrap();
        assert!(rt.set_primary_input_method("SmartCantonese"));
        rt.check_and_reload_config_if_needed(true, true);
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        for b in b"or" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let or_snap = sess.snapshot(&rt, false);
        assert!(or_snap.candidates.iter().any(|c| c == "我"));
        assert!(sess.english_fallback_keys.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        let _ = fs::remove_file(&custom_en_path);
        rt.check_and_reload_config_if_needed(true, true);

        // 4. Semantic full-span Cantonese coverage (`#2`) & `#10`:
        //    - Colliding non-phrase NewYale `forget` (`for`+`get` = `火`+`吉`) and `meeting` (`mee`+`ting` = `尾`+`停`)
        //      transition cleanly to English fallback (`唔記得`, `開會`).
        //    - Single Cantonese syllable `long` (`浪`), attested phrase `heunggong` (`香港`), and explicit separator `for'get`
        //      stay in pure SmartCantonese.
        for (word, expected) in [("forget", "唔記得"), ("meeting", "開會")] {
            for b in word.bytes() {
                sess.handle_ov_key(&mut rt, b as u32, 0, "");
            }
            let snap = sess.snapshot(&rt, false);
            assert_eq!(snap.composing_text, word);
            assert_eq!(snap.candidates[0], expected);
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }
        for (word, expected) in [("long", "浪"), ("heunggong", "香港")] {
            for b in word.bytes() {
                sess.handle_ov_key(&mut rt, b as u32, 0, "");
            }
            let snap = sess.snapshot(&rt, false);
            assert!(sess.english_fallback_keys.is_empty());
            assert_eq!(snap.candidates[0], expected);
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }
        for b in b"for'get" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert!(sess.english_fallback_keys.is_empty());
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>ShiftKeyAlwaysCommitUppercaseCharacters</key><string>false</string>\
             </dict></plist>\n",
        )
        .unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        for b in b"forget" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sh_snap = sess.handle_ov_key(&mut rt, b'A' as u32, MOD_SHIFT, "");
        assert_eq!(sh_snap.committed_text, "forgeta");

        // 5. CodeRabbit #6, #7, #8, #9: BlendedMixed ESC=false, alphabetic selkey live guard, Shift+? wildcard, BIG5 filter
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.BlendedMixed.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
             <key>CangjieGeneration</key><string>3</string>\
             <key>CandidateSelectionKeys</key><string>asdfghjkl</string>\
             <key>ClearComposingTextWithEsc</key><string>false</string>\
             <key>UseCharactersSupportedByEncoding</key><string>BIG-5</string>\
             <key>UseDynamicFrequency</key><string>false</string>\
             </dict></plist>\n",
        )
        .unwrap();
        assert!(rt.set_primary_input_method(BLENDED_MIXED_ID));
        rt.check_and_reload_config_if_needed(true, true);
        sess.activate(&mut rt);

        // #7: live typing `a` then `a` appends (`aa` -> `昌`), does NOT fire selkey `'a'`, and masks badge to `·`
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let live_snap = sess.snapshot(&rt, false);
        assert!(live_snap.selection_keys.iter().all(|k| *k == '\u{00B7}'));
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        let aa_snap = sess.snapshot(&rt, false);
        assert_eq!(aa_snap.candidates[0], "昌");
        // #6: ClearComposingTextWithEsc=false beeps and preserves buffer
        let esc_snap = sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        assert!(esc_snap.beep && !esc_snap.composing_text.is_empty());
        // Locking panel via Down unmasks alphabetic selkeys and selects `昌` with `a`
        let locked_snap = sess.handle_ov_key(&mut rt, KEY_DOWN, 0, "");
        assert_eq!(locked_snap.selection_keys[0], 'a');
        let picked = sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        assert_eq!(picked.committed_text, "昌");

        // #8: physical Shift+? wildcard accepted while composing (`h` + Shift+`?` + `i` -> `我`)
        sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'?' as u32, MOD_SHIFT, "");
        sess.handle_ov_key(&mut rt, b'i' as u32, 0, "");
        let wc_snap = sess.snapshot(&rt, false);
        assert!(wc_snap.candidates.iter().any(|c| c == "我"));
        sess.clear();

        // #9: BIG5 encoding filter excludes non-Big5 `𨋢` while keeping Big5 `電梯` in both `@E:` and `@CI:`
        for b in b"lift" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let lift_snap = sess.snapshot(&rt, false);
        assert!(!lift_snap.candidates.iter().any(|c| c == "𨋢"));
        assert!(lift_snap.candidates.iter().any(|c| c == "電梯"));
        sess.clear();
        for b in b"dt" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let dt_snap = sess.snapshot(&rt, false);
        assert!(!dt_snap.candidates.iter().any(|c| c == "𨋢"));
        assert!(dt_snap.candidates.iter().any(|c| c == "電梯"));
        sess.clear();

        // 6. CodeRabbit #12: Stroke5 `lu` (`l`->`p`, `u`->`n`) renders `丿丶`, NOT raw `lu`
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.activate(&mut rt);
        for b in b"lu" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let st5_snap = sess.snapshot(&rt, false);
        assert_eq!(st5_snap.composing_text, "丿丶");
        assert!(st5_snap.candidates.iter().any(|c| c == "八"));

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1036_plist_no_clobber_cin_retry_and_blended_wildcard_empty() {
        let root = std::env::temp_dir().join(format!(
            "kk_engine_v1036_resilience_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(user_dir.join("DataTables").join("Generic")).unwrap();

        let klm_path = data_dir.join("Databases").join("KeyKeyLexicon.klm");
        let cj3 = crate::cin::CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie\n%cname 倉頡\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n",
        )
        .unwrap();
        let system_cins = vec![cj3];
        let input = crate::klm::KlmBuildInput {
            version: "1.0.36-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins,
            canned_messages_xml: String::new(),
        };
        crate::klm::write_klm_file(&klm_path, &input).unwrap();

        // 1. Corrupt/partially-readable existing plist must NOT be clobbered on EngineRuntime::initialize.
        let loader_plist_path = user_dir.join(format!("{LOADER_IDENTIFIER}.plist"));
        let sentinel = b"<plist><dict><transient_corrupt_sentinel";
        fs::write(&loader_plist_path, sentinel).unwrap();
        {
            let rt_corrupt = EngineRuntime::initialize(
                data_dir.clone(),
                user_dir.clone(),
                "zh_HK".to_string(),
            )
            .unwrap();
            assert_eq!(
                fs::read(&loader_plist_path).unwrap(),
                sentinel,
                "EngineRuntime::initialize must never overwrite an existing unreadable plist on disk"
            );
            drop(rt_corrupt);
        }

        // Write valid plist and custom .cin, then verify scan_user_cins preserves prior table on
        // transient parse error and retries cleanly once valid again.
        let valid_plist = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>BlendedMixed</string></dict></plist>";
        fs::write(&loader_plist_path, valid_plist.as_bytes()).unwrap();
        let custom_cin_path = user_dir
            .join("DataTables")
            .join("Generic")
            .join("TransientTest.cin");
        let valid_cin = "%gen_inp\n%ename TransientTest\n%cname 暫態測試\n%selkey 123456789\n%keyname begin\na 日\n%keyname end\n%chardef begin\na 日\n%chardef end\n";
        fs::write(&custom_cin_path, valid_cin.as_bytes()).unwrap();

        let mut rt = EngineRuntime::initialize(
            data_dir.clone(),
            user_dir.clone(),
            "zh_HK".to_string(),
        )
        .unwrap();
        assert!(rt.lookup_cin_table("Generic-TransientTest-cin").is_some());

        // Replace file with an unreadable directory/invalid binary UTF-16 or empty content; simulate
        // parse failure by removing and recreating a directory with the same name briefly? Even simpler:
        // write invalid UTF-8 bytes or check parse_file Err by replacing with a directory, then restore!
        fs::remove_file(&custom_cin_path).unwrap();
        fs::create_dir(&custom_cin_path).unwrap();
        let _ = rt.scan_user_cins(true);
        assert!(
            rt.lookup_cin_table("Generic-TransientTest-cin").is_some(),
            "transient CinTable::parse_file error must retain previously loaded table"
        );
        fs::remove_dir(&custom_cin_path).unwrap();
        let updated_cin = "%gen_inp\n%ename TransientTest\n%cname 暫態測試\n%selkey 123456789\n%keyname begin\na 日\nb 月\n%keyname end\n%chardef begin\na 日\nb 月\n%chardef end\n";
        fs::write(&custom_cin_path, updated_cin.as_bytes()).unwrap();
        let _ = rt.scan_user_cins(false);
        let reloaded = rt
            .lookup_cin_table("Generic-TransientTest-cin")
            .expect("reloaded custom cin after recovery");
        assert_eq!(reloaded.lookup_exact("b"), vec!["月".to_string()]);

        // 3. BlendedMixed wildcard zero-match must NOT leave an empty-visible CandidateState::Blended.
        assert!(rt.set_primary_input_method("BlendedMixed"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        sess.handle_ov_key(&mut rt, b'a' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'?' as u32, MOD_SHIFT, "");
        sess.handle_ov_key(&mut rt, b'z' as u32, 0, "");
        sess.handle_ov_key(&mut rt, b'z' as u32, 0, "");
        let wc_zero = sess.snapshot(&rt, false);
        assert!(
            !wc_zero.candidate_visible && wc_zero.candidates.is_empty(),
            "BlendedMixed wildcard zero-match must close candidates instead of empty-visible state"
        );

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1037_generic_en_gating_and_no_dead_sqlite_writes() {
        let root = std::env::temp_dir().join(format!(
            "keykey_v1037_generic_en_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@E:go".to_string(), vec![("去".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:hour".to_string(), vec![("小時".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:house".to_string(), vec![("屋".to_string(), -1.1, 0.0)]);
        unigrams.insert("@E:man".to_string(), vec![("男人".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:manage".to_string(), vec![("管理".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:sun".to_string(), vec![("太陽".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:ok".to_string(), vec![("好啦".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:forget".to_string(), vec![("唔記得".to_string(), -1.0, 0.0)]);

        let relaxhk_cin = CinTable::parse_str(
            "Generic-Relaxhk-cin",
            "%gen_inp\n%ename Relaxhk\n%cname 鬆馳耶魯\n%selkey 123456789\n%keyname begin\na a\ne e\nf f\ng g\nh h\nk k\nm m\nn n\no o\nr r\ns s\nt t\nu u\n%keyname end\n%chardef begin\ngo 個\nhou 好\nman 文\nman 問\nsun 新\n%chardef end\n",
        )
        .unwrap();
        let st5_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename stroke5\n%cname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\ns 丨\np 丿\nn 丶\nz 乙\n%keyname end\n%chardef begin\npn 八\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.37-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![relaxhk_cin, st5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>Generic-Relaxhk-cin</string>\
             <key>EnableEnglishTranslation</key><string>true</string>\
             </dict></plist>",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-Relaxhk-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>ComposeWhileTyping</key><string>true</string>\
             <key>UseDynamicFrequency</key><string>true</string>\
             <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>\
             </dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init v1.0.37 test runtime");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. 2-letter `.cin` match stays pure (matches SmartCantonese / HanyuPinyin `len >= 3` gate)
        for b in b"go" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let go_snap = sess.snapshot(&rt, false);
        assert_eq!(go_snap.candidates, vec!["個".to_string()]);
        assert!(go_snap.candidate_annotations.is_empty());
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "個");

        // 2. 3-letter `.cin` single match does NOT expand English prefixes (`hour`/`house`)
        //    and preserves 1-candidate live `Space` commit.
        for b in b"hou" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let hou_snap = sess.snapshot(&rt, false);
        assert_eq!(hou_snap.candidates, vec!["好".to_string()]);
        assert!(hou_snap.candidate_annotations.is_empty());
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "好");

        // 3. 3-letter `.cin` match with exact `@E:` appends exact ONLY (excludes `@E:manage` prefix)
        //    and selecting / Ctrl+Backspace resetting the appended `@E:` item writes zero DB rows.
        for b in b"man" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let man_snap = sess.snapshot(&rt, false);
        assert_eq!(man_snap.candidates, vec!["文", "問", "男人"]);
        assert_eq!(man_snap.candidate_annotations, vec!["", "", "man · 英譯"]);

        // Highlight appended `@E:` item (`男人`, index 2) and try Ctrl+Backspace -> beeps, preserves list, no DB write
        sess.highlight_candidate_at_global_index(&mut rt, 2);
        let del_en = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, MOD_CTRL, "");
        assert!(del_en.beep);
        assert_eq!(del_en.candidates, vec!["文", "問", "男人"]);
        assert_eq!(del_en.candidate_annotations, vec!["", "", "man · 英譯"]);

        // Select appended `@E:` item (`3` -> `男人`) -> commits cleanly without dead `generic_candidate_order` write
        assert_eq!(sess.handle_ov_key(&mut rt, b'3' as u32, 0, "").committed_text, "男人");
        assert!(
            !rt.user_cache
                .generic_orders
                .contains_key(&("Generic-Relaxhk-cin".to_string(), "man".to_string())),
            "selecting appended @E: candidate must not pollute generic_candidate_order"
        );

        // 4. Real `.cin` selection STILL records MRU order, and Ctrl+Backspace reset preserves `@E:` annotations.
        for b in b"man" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.handle_ov_key(&mut rt, b'2' as u32, 0, "").committed_text, "問");
        for b in b"man" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let reordered = sess.snapshot(&rt, false);
        assert_eq!(reordered.candidates, vec!["問", "文", "男人"]);
        assert_eq!(reordered.candidate_annotations, vec!["", "", "man · 英譯"]);

        // Reset `問` via Ctrl+Backspace -> restores `文` #1 AND keeps `man · 英譯` annotation intact
        let reset_snap = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, MOD_CTRL, "");
        assert!(!reset_snap.beep);
        assert_eq!(reset_snap.candidates, vec!["文", "問", "男人"]);
        assert_eq!(reset_snap.candidate_annotations, vec!["", "", "man · 英譯"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4b. Single `.cin` candidate + exact `@E:` (`sun` -> `新`, `太陽`) must NOT write a dead
        //     1-candidate `.cin` row to `generic_candidate_order` when selecting the sole `.cin` item.
        for b in b"sun" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let sun_snap = sess.snapshot(&rt, false);
        assert_eq!(sun_snap.candidates, vec!["新", "太陽"]);
        assert_eq!(sun_snap.candidate_annotations, vec!["", "sun · 英譯"]);
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "新");
        assert!(
            !rt.user_cache
                .generic_orders
                .contains_key(&("Generic-Relaxhk-cin".to_string(), "sun".to_string())),
            "selecting sole .cin candidate alongside appended @E: must not write unproductive generic_candidate_order row"
        );

        // 5. Zero-match `.cin` key still allows 2-letter exact (`ok`) and prefix (`forg` -> `forget`) + `EN`
        for b in b"ok" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let ok_snap = sess.snapshot(&rt, false);
        assert_eq!(ok_snap.candidates, vec!["好啦", "ok"]);
        assert_eq!(ok_snap.candidate_annotations, vec!["ok · 英譯", "EN"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        for b in b"forg" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let forg_snap = sess.snapshot(&rt, false);
        assert_eq!(forg_snap.candidates, vec!["唔記得", "forg"]);
        assert_eq!(forg_snap.candidate_annotations, vec!["forget · 英譯", "EN"]);
        assert_eq!(sess.handle_ov_key(&mut rt, b'2' as u32, 0, "").committed_text, "forg");
        assert!(
            !rt.user_cache
                .generic_orders
                .contains_key(&("Generic-Relaxhk-cin".to_string(), "forg".to_string())),
            "selecting EN fallback candidate must not pollute generic_candidate_order"
        );

        // 6. Stroke5 `compose_generic_english_only` selection writes zero rows to `generic_candidate_order`
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.activate(&mut rt);
        for b in b"forget" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "唔記得");
        assert!(
            !rt.user_cache
                .generic_orders
                .contains_key(&("Generic-stroke5-cin".to_string(), "forget".to_string())),
            "Stroke5 English-only selection must not pollute generic_candidate_order"
        );

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1037_quick_english_backspace_and_stroke5_non_stroke_o_words() {
        let root = std::env::temp_dir().join(format!(
            "kk_v1037_quick_st5_en_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert("@E:but".to_string(), vec![("但係".to_string(), -1.0, 0.0), ("不過".to_string(), -1.2, 0.0)]);
        unigrams.insert("@E:forget".to_string(), vec![("唔記得".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:go".to_string(), vec![("去".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:good".to_string(), vec![("好".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:to".to_string(), vec![("到".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:do".to_string(), vec![("做".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:fly".to_string(), vec![("飛".to_string(), -1.0, 0.0)]);

        let simplex_cin = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename simplex\n%cname 速成\n%selkey 123456789\n%keyname begin\nb 月\nu 山\nt 廿\nf 火\no 人\nr 口\ng 土\ne 水\n%keyname end\n%chardef begin\nbu 股\nbu 脫\nfo 伙\nfo 煲\n%chardef end\n",
        )
        .unwrap();
        let simplex5_cin = CinTable::parse_str(
            "Generic-simplex5-hk-cin",
            "%gen_inp\n%ename simplex5_hk\n%cname 速成五代\n%selkey 123456789\n%keyname begin\nb 月\nu 山\nt 廿\n%keyname end\n%chardef begin\nbu 股\nbu 脫\n%chardef end\n",
        )
        .unwrap();
        let st5_cin = CinTable::parse_str(
            "Generic-stroke5-cin",
            "%gen_inp\n%ename stroke5\n%cname 五筆畫\n%selkey 123456789\n%keyname begin\nh 一\ns 丨\np 丿\nn 丶\nz 乙\n%keyname end\n%chardef begin\nh 一\nhp 大\nn 丶\nnh 主\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.37-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![simplex_cin, simplex5_cin, st5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>Generic-simplex-cin</string>\
             <key>EnableEnglishTranslation</key><string>true</string>\
             </dict></plist>",
        )
        .unwrap();
        for im_id in ["Generic-simplex-cin", "Generic-simplex5-hk-cin"] {
            fs::write(
                user_dir.join(format!("com.keykeywin.KeyKey.{im_id}.plist")),
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
                 <key>ComposeWhileTyping</key><string>false</string>\
                 <key>ShouldCommitAtMaximumRadicalLength</key><string>false</string>\
                 <key>MaximumRadicalLength</key><string>2</string>\
                 </dict></plist>",
            )
            .unwrap();
        }
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-stroke5-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>ComposeWhileTyping</key><string>true</string>\
             <key>UseUiojklStrokeKeys</key><string>false</string>\
             </dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init v1.0.37 quick/stroke5 runtime");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Quick 3 & Quick 5: `b -> u -> Space -> t` (`but`), `Backspace` (`bu` Quick popup reopens),
        //    then `t` again (`but` re-enters live English lookup cleanly without beeping or extra Space).
        for im_id in ["Generic-simplex-cin", "Generic-simplex5-hk-cin"] {
            assert!(rt.set_primary_input_method(im_id));
            sess.activate(&mut rt);
            for &k in &[b'b' as u32, b'u' as u32, KEY_SPACE, b't' as u32] {
                assert!(sess.test_ov_key(&mut rt, k, 0), "{im_id}: test_ov_key must claim {k}");
                let st = sess.handle_ov_key(&mut rt, k, 0, "");
                assert!(st.handled && !st.beep, "{im_id}: key {k} must succeed without beep");
            }
            let but_snap = sess.snapshot(&rt, false);
            assert_eq!(but_snap.candidates.first().map(|s| s.as_str()), Some("但係"));

            assert!(sess.test_ov_key(&mut rt, KEY_BACKSPACE, 0));
            let bs_snap = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
            assert!(bs_snap.handled && !bs_snap.beep);
            assert!(
                bs_snap.candidate_visible && bs_snap.candidates == vec!["股", "脫"],
                "{im_id}: Backspace from live 'but' back to 'bu' must reopen 2-key Quick panel, got {:?}",
                bs_snap.candidates
            );

            assert!(sess.test_ov_key(&mut rt, b't' as u32, 0));
            let re_t = sess.handle_ov_key(&mut rt, b't' as u32, 0, "");
            assert!(re_t.handled && !re_t.beep, "{im_id}: re-typing 't' after Backspace must not beep");
            assert_eq!(re_t.candidates.first().map(|s| s.as_str()), Some("但係"));
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }

        // 2. Quick 3 multi-letter word `f-o-Space-r-g-e-t -> Backspace -> t` keeps live English open across Backspace.
        assert!(rt.set_primary_input_method("Generic-simplex-cin"));
        sess.activate(&mut rt);
        for &k in &[b'f' as u32, b'o' as u32, KEY_SPACE, b'r' as u32, b'g' as u32, b'e' as u32, b't' as u32] {
            let st = sess.handle_ov_key(&mut rt, k, 0, "");
            assert!(st.handled && !st.beep);
        }
        assert_eq!(sess.snapshot(&rt, false).candidates.first().map(|s| s.as_str()), Some("唔記得"));
        let bs_forge = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(bs_forge.candidate_visible && bs_forge.candidates.first().map(|s| s.as_str()) == Some("唔記得"));
        let re_forget = sess.handle_ov_key(&mut rt, b't' as u32, 0, "");
        assert!(!re_forget.beep && re_forget.candidates.first().map(|s| s.as_str()) == Some("唔記得"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Quick 3 direct `b-u-t` without Space also extends smoothly when `EnableEnglishTranslation=true`.
        for &k in &[b'b' as u32, b'u' as u32, b't' as u32] {
            assert!(sess.test_ov_key(&mut rt, k, 0));
            let st = sess.handle_ov_key(&mut rt, k, 0, "");
            assert!(st.handled && !st.beep);
        }
        assert_eq!(sess.snapshot(&rt, false).candidates.first().map(|s| s.as_str()), Some("但係"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. 5-Stroke (`Generic-stroke5-cin` with default `UseUiojklStrokeKeys=false`, where `'o'` is
        //    the `*` wildcard alias) + `EnableEnglishTranslation=true`: 2-letter words whose 1st letter
        //    is non-stroke and 2nd letter is `'o'` (`go`, `to`, `do`) must enter English translation
        //    (`is_wildcard == false`) instead of Stroke5's `o -> *` wildcard.
        assert!(rt.set_primary_input_method("Generic-stroke5-cin"));
        sess.activate(&mut rt);
        for (word, expected_zh) in [("go", "去"), ("to", "到"), ("do", "做")] {
            for b in word.bytes() {
                assert!(sess.test_ov_key(&mut rt, b as u32, 0), "stroke5 default test_ov_key '{word}'");
                let st = sess.handle_ov_key(&mut rt, b as u32, 0, "");
                assert!(st.handled && !st.beep, "stroke5 default handle_ov_key '{word}'");
            }
            assert!(
                matches!(&sess.candidates, CandidateState::Generic { is_wildcard: false, .. }),
                "Stroke5 default '{word}' must stay out of wildcard state, got {:?}",
                sess.candidates
            );
            let snap = sess.snapshot(&rt, false);
            assert!(
                snap.candidate_visible && snap.candidates.first().map(|s| s.as_str()) == Some(expected_zh),
                "Stroke5 default '{word}' must translate to '{expected_zh}', got {:?}",
                snap.candidates
            );
            assert!(
                snap.candidates.iter().any(|c| c == word),
                "Stroke5 default '{word}' must include literal EN fallback"
            );
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }

        // 5. 5-Stroke default-layout Backspace round-trip: `good -> Backspace -> Backspace -> go` keeps `去` live.
        for b in b"good" {
            sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        assert_eq!(sess.snapshot(&rt, false).candidates.first().map(|s| s.as_str()), Some("好"));
        sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        let back_go = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, 0, "");
        assert!(
            matches!(&sess.candidates, CandidateState::Generic { is_wildcard: false, .. }),
            "Stroke5 default Backspace to 'go' must stay in English mode"
        );
        assert!(
            back_go.candidate_visible && back_go.candidates.first().map(|s| s.as_str()) == Some("去"),
            "Stroke5 default Backspace from 'good' back to 'go' must keep English translation '去', got {:?}",
            back_go.candidates
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 6. Default layout (`UseUiojklStrokeKeys=false`) pure-stroke + `'o'` (`ho` and alias `jo`)
        //    must perform genuine `h*` wildcard expansion (`is_wildcard == true`, returning both `一` and `大`,
        //    not an exact `hp -> 大` lookup).
        for pat in ["ho", "jo"] {
            for b in pat.bytes() {
                sess.handle_ov_key(&mut rt, b as u32, 0, "");
            }
            assert!(
                matches!(&sess.candidates, CandidateState::Generic { is_wildcard: true, .. }),
                "Stroke5 default '{pat}' must enter wildcard state (is_wildcard == true), got {:?}",
                sess.candidates
            );
            let wc_snap = sess.snapshot(&rt, false);
            assert_eq!(
                wc_snap.candidates,
                vec!["一", "大"],
                "Stroke5 default '{pat}' wildcard expansion must match both 'h' (一) and 'hp' (大)"
            );
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }

        sess.deactivate(&mut rt);
        drop(rt);

        // 7. UIOJKL layout (`UseUiojklStrokeKeys=true`, where `'o'` -> stroke `'p'` and `'l'` is `*`):
        //    verify non-stroke English words (`go`, `to`, `do`, and `'l'`-ending prefix `fl -> 飛`) stay
        //    in English translation (`is_wildcard == false`), while pure-stroke + `'l'` (`hl`, `ul`)
        //    performs genuine `h*` wildcard expansion (`is_wildcard == true`, `["一", "大"]`).
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.Generic-stroke5-cin.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>ComposeWhileTyping</key><string>true</string>\
             <key>UseUiojklStrokeKeys</key><string>true</string>\
             </dict></plist>",
        )
        .unwrap();
        let mut rt_uiojkl = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init v1.0.37 stroke5 UIOJKL runtime");
        assert!(rt_uiojkl.set_primary_input_method("Generic-stroke5-cin"));
        let mut sess_uiojkl = EngineSession::new();
        sess_uiojkl.activate(&mut rt_uiojkl);
        for (word, expected_zh) in [("go", "去"), ("to", "到"), ("do", "做"), ("fl", "飛")] {
            for b in word.bytes() {
                assert!(sess_uiojkl.test_ov_key(&mut rt_uiojkl, b as u32, 0), "stroke5 UIOJKL test_ov_key '{word}'");
                let st = sess_uiojkl.handle_ov_key(&mut rt_uiojkl, b as u32, 0, "");
                assert!(st.handled && !st.beep, "stroke5 UIOJKL handle_ov_key '{word}'");
            }
            assert!(
                matches!(&sess_uiojkl.candidates, CandidateState::Generic { is_wildcard: false, .. }),
                "Stroke5 UIOJKL '{word}' must stay out of wildcard state, got {:?}",
                sess_uiojkl.candidates
            );
            let snap = sess_uiojkl.snapshot(&rt_uiojkl, false);
            assert!(
                snap.candidate_visible && snap.candidates.first().map(|s| s.as_str()) == Some(expected_zh),
                "Stroke5 UIOJKL '{word}' must translate to '{expected_zh}', got {:?}",
                snap.candidates
            );
            sess_uiojkl.handle_ov_key(&mut rt_uiojkl, KEY_ESC, 0, "");
        }
        for pat in ["hl", "ul"] {
            for b in pat.bytes() {
                sess_uiojkl.handle_ov_key(&mut rt_uiojkl, b as u32, 0, "");
            }
            assert!(
                matches!(&sess_uiojkl.candidates, CandidateState::Generic { is_wildcard: true, .. }),
                "Stroke5 UIOJKL '{pat}' must enter wildcard state (is_wildcard == true), got {:?}",
                sess_uiojkl.candidates
            );
            let wc_snap = sess_uiojkl.snapshot(&rt_uiojkl, false);
            assert_eq!(
                wc_snap.candidates,
                vec!["一", "大"],
                "Stroke5 UIOJKL '{pat}' wildcard expansion must match both 'h' (一) and 'hp' (大)"
            );
            sess_uiojkl.handle_ov_key(&mut rt_uiojkl, KEY_ESC, 0, "");
        }

        sess_uiojkl.deactivate(&mut rt_uiojkl);
        drop(rt_uiojkl);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v1038_blended_mixed_cj3_cj5_dual_code_alphanum_url_radical_hint_and_bigram() {
        let root = std::env::temp_dir().join(format!(
            "kk_v1038_blended_formula_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let cj3_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename cj\n%cname 倉頡三代\n%selkey 123456789\n\
             %keyname begin\na 日\nb 月\nc 金\nd 木\nf 火\ng 土\nh 竹\ni 戈\nl 中\nm 一\no 人\np 心\nq 手\nr 口\nv 女\nw 田\nx 難\nz 重\n%keyname end\n\
             %chardef begin\n\
             oi 伐\n\
             igp 應\n\
             dlwv 樓\n\
             odf 係\n\
             odf 休\n\
             grmbc 頡\n\
             dllmi 蠶\n\
             abcaa 一\n\
             abcab 二\n\
             abcac 三\n\
             abcad 四\n\
             abcae 五\n\
             abcaf 六\n\
             abcag 七\n\
             abcah 八\n\
             abcai 九\n\
             abcaj 十\n\
             abcak 百\n\
             abcal 千\n\
             abcd 測\n\
             zxab ，\n\
             za あ\n\
             zc い\n\
             hqi 我\n\
             a 日\n\
             %chardef end\n",
        )
        .unwrap();
        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename cj5_hk\n%cname 倉頡五代\n%selkey 123456789\n\
             %keyname begin\na 日\nb 月\nc 金\nd 木\nf 火\ng 土\nh 竹\ni 戈\nl 中\nm 一\no 人\np 心\nq 手\nr 口\nv 女\nw 田\nx 難\nz 重\n%keyname end\n\
             %chardef begin\n\
             oi 伐\n\
             iogp 應\n\
             dllv 樓\n\
             odf 煲\n\
             grmbc 頡\n\
             dllmi 蠶\n\
             zxab ，\n\
             za あ\n\
             %chardef end\n",
        )
        .unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@C:oi".to_string(),
            vec![
                ("愛".to_string(), -1.0, 0.0),
                ("哀".to_string(), -2.0, 0.0),
                ("靄".to_string(), -3.0, 0.0),
            ],
        );
        unigrams.insert("@C:za".to_string(), vec![("炸".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:zau".to_string(), vec![("走".to_string(), -1.0, 0.0)]);
        unigrams.insert("@C:hoeng".to_string(), vec![("香".to_string(), -1.0, 0.0)]);
        unigrams.insert("@CI:tlw".to_string(), vec![("銅鑼灣\t1".to_string(), -1.0, 0.0)]);
        unigrams.insert("@CI:zc".to_string(), vec![("正常\t1".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:zero".to_string(), vec![("零".to_string(), -1.0, 0.0)]);
        unigrams.insert("@E:zoom".to_string(), vec![("縮放".to_string(), -1.0, 0.0)]);

        let bigrams = vec![("香".to_string(), "@C:oi".to_string(), "靄".to_string(), -0.25)];

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.0.38-test".to_string(),
            unigrams,
            bigrams,
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj3_cin, cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>BlendedMixed</string>\
             </dict></plist>",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.BlendedMixed.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>CangjieGeneration</key><string>3</string>\
             <key>UseDynamicFrequency</key><string>true</string>\
             </dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init v1.0.38 blended runtime");
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let type_str = |s: &mut EngineSession, r: &mut EngineRuntime, txt: &str| {
            for b in txt.bytes() {
                let mods = if b.is_ascii_uppercase() { MOD_SHIFT } else { 0 };
                let pred = s.test_ov_key(r, b as u32, mods);
                let step = s.handle_ov_key(r, b as u32, mods, "");
                assert_eq!(
                    pred, step.handled,
                    "test_ov_key bijection mismatch on byte {:?} while typing {:?}",
                    b as char, txt
                );
                assert!(step.handled && !step.beep, "unexpected reject/beep on {:?} in {:?}", b as char, txt);
            }
        };

        // 1. Seamless CJ3 + CJ5 dual-code merge (with CJ3 preferred):
        //    - CJ3 `igp` AND CJ5 `iogp` both produce `應` (with radical preedit `戈人土心`).
        //    - CJ3 `dlwv` AND CJ5 `dllv` both produce `樓` (with radical preedit `木中中女`).
        //    - Colliding `odf`: preferred CJ3 (`係`, `休`) ahead of sibling CJ5 (`煲`), with distinct per-table MRU.
        for (code, expected_preedit) in [
            ("igp", "戈土心"),
            ("iogp", "戈人土心"),
            ("dlwv", "木中田女"),
            ("dllv", "木中中女"),
        ] {
            type_str(&mut sess, &mut rt, code);
            let snap = sess.snapshot(&rt, false);
            assert_eq!(snap.composing_text, expected_preedit, "preedit for {code}");
            assert_eq!(
                snap.candidates.first().map(|s| s.as_str()),
                Some(if code.starts_with('i') { "應" } else { "樓" }),
                "dual-code top candidate for {code}"
            );
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }

        type_str(&mut sess, &mut rt, "odf");
        let odf_snap = sess.snapshot(&rt, false);
        assert_eq!(odf_snap.candidates[0], "係");
        assert_eq!(odf_snap.candidates[1], "休");
        assert_eq!(odf_snap.candidates[2], "煲");
        // Selecting CJ5 sibling `煲` (`3`) must NOT clobber CJ3's `odf` MRU order (`係` remains #1).
        let pick_cj5 = sess.handle_ov_key(&mut rt, b'3' as u32, 0, "");
        assert_eq!(pick_cj5.committed_text, "煲");
        type_str(&mut sess, &mut rt, "odf");
        let odf_after = sess.snapshot(&rt, false);
        assert_eq!(odf_after.candidates[0], "係", "CJ3 #1 must stay intact after picking CJ5 sibling");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 2. Dynamic remaining-radical hints (`grmb` -> `頡 (grmbc (+金) · 倉)`, `dllm` -> `蠶 (dllmi (+戈) · 倉)`)
        //    and shortest-code-first ranking when >=12 lexicographically earlier 5-letter codes precede a 4-letter code.
        for (prefix, expected_char, expected_ann) in [
            ("grmb", "頡", "grmbc (+金) · 倉"),
            ("dllm", "蠶", "dllmi (+戈) · 倉"),
        ] {
            type_str(&mut sess, &mut rt, prefix);
            let snap = sess.snapshot(&rt, false);
            assert_eq!(snap.candidates.first().map(|s| s.as_str()), Some(expected_char));
            assert_eq!(snap.candidate_annotations.first().map(|s| s.as_str()), Some(expected_ann));
            sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        }

        type_str(&mut sess, &mut rt, "abc");
        let abc_snap = sess.snapshot(&rt, false);
        assert_eq!(
            abc_snap.candidates.first().map(|s| s.as_str()),
            Some("測"),
            "4-letter abcd must rank #1 ahead of 12 earlier 5-letter abcaa..abcal codes"
        );
        assert_eq!(
            abc_snap.candidate_annotations.first().map(|s| s.as_str()),
            Some("abcd (+木) · 倉")
        );
        let abc_cj_count = abc_snap
            .candidate_annotations
            .iter()
            .filter(|a| a.ends_with(" · 倉"))
            .count();
        assert_eq!(abc_cj_count, 6, "prefix completions must preserve the 6-result output cap");
        assert_eq!(
            &abc_snap.candidates[1..6],
            &["一", "二", "三", "四", "五"],
            "remaining 5 prefix slots must fill with the top 5 five-letter completions"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. Clean `zx*` z-prefix rule:
        //    - `zxab` still surfaces Cangjie punctuation `，`
        //    - `za`, `zc`, `zero` do NOT emit Cangjie Hiragana `あ`/`い` and surface Cantonese (`炸`, `正常`) / English (`零`).
        type_str(&mut sess, &mut rt, "zxab");
        assert_eq!(sess.snapshot(&rt, false).candidates.first().map(|s| s.as_str()), Some("，"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        type_str(&mut sess, &mut rt, "za");
        let za_snap = sess.snapshot(&rt, false);
        assert!(!za_snap.candidates.iter().any(|c| c == "あ"));
        assert_eq!(za_snap.candidates.first().map(|s| s.as_str()), Some("炸"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        type_str(&mut sess, &mut rt, "zc");
        let zc_snap = sess.snapshot(&rt, false);
        assert!(!zc_snap.candidates.iter().any(|c| c == "い"));
        assert_eq!(zc_snap.candidates.first().map(|s| s.as_str()), Some("正常"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        type_str(&mut sess, &mut rt, "zero");
        let zero_snap = sess.snapshot(&rt, false);
        assert_eq!(zero_snap.candidates.first().map(|s| s.as_str()), Some("零"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. Continuous alphanumeric / email / URL typing + punctuation boundary + in-range digit selection:
        //    - `tklau315@gmail.com` + `,` -> `"tklau315@gmail.com，"`
        //    - `iphone17`, `keykey_mac`, `www.gov.hk`, `https://keithli.com/KeyKeyWin?v=1`, out-of-range `gpt4`
        //    - In-range `oi + 2` still selects Cantonese `愛`; `tlw + 1` selects `銅鑼灣`.
        type_str(&mut sess, &mut rt, "tklau315@gmail.com");
        let email_snap = sess.snapshot(&rt, false);
        assert_eq!(email_snap.composing_text, "tklau315@gmail.com");
        assert_eq!(email_snap.candidates, vec!["tklau315@gmail.com"]);
        assert_eq!(email_snap.candidate_annotations, vec!["EN"]);
        let email_comma = sess.handle_ov_key(&mut rt, b',' as u32, 0, "");
        assert_eq!(email_comma.committed_text, "tklau315@gmail.com，");

        for token in [
            "iphone17",
            "keykey_mac",
            "www.gov.hk",
            "https://keithli.com/KeyKeyWin?v=1",
            "gpt4",
        ] {
            type_str(&mut sess, &mut rt, token);
            let snap = sess.snapshot(&rt, false);
            assert_eq!(snap.composing_text, token);
            let ent = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
            assert_eq!(ent.committed_text, token);
        }

        // In-range selection `oi + 2` -> `愛`, while out-of-range `oi + 8` appends `'8'` into ASCII Token Mode (`oi8`).
        type_str(&mut sess, &mut rt, "oi");
        let oi_pick2 = sess.handle_ov_key(&mut rt, b'2' as u32, 0, "");
        assert_eq!(oi_pick2.committed_text, "愛");

        type_str(&mut sess, &mut rt, "oi");
        assert!(sess.test_ov_key(&mut rt, b'8' as u32, 0));
        let oi_digit8 = sess.handle_ov_key(&mut rt, b'8' as u32, 0, "");
        assert!(oi_digit8.handled && !oi_digit8.beep && oi_digit8.composing_text == "oi8");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 5. Idle post-digit half-width `.` / `,` / `:` pass-through (`12:30`, `3.14`, `1,000.50`) vs Chinese `。`.
        for (digit_key, punct_key) in [(b'2', b':'), (b'3', b'.'), (b'1', b',')] {
            assert!(!sess.test_ov_key(&mut rt, digit_key as u32, 0));
            let d_step = sess.handle_ov_key(&mut rt, digit_key as u32, 0, "");
            assert!(!d_step.handled);
            assert!(
                !sess.test_ov_key(&mut rt, punct_key as u32, 0),
                "idle post-digit {:?} must report test_ov_key == false",
                punct_key as char
            );
            let p_step = sess.handle_ov_key(&mut rt, punct_key as u32, 0, "");
            assert!(
                !p_step.handled,
                "idle post-digit {:?} must pass through half-width",
                punct_key as char
            );
        }
        // Space or Chinese commit resets the post-digit flag so `.` returns to full-width `。`.
        sess.note_passthrough_key(KEY_SPACE, 0);
        assert!(sess.test_ov_key(&mut rt, b'.' as u32, 0));
        let zh_period = sess.handle_ov_key(&mut rt, b'.' as u32, 0, "");
        assert_eq!(zh_period.committed_text, "。");

        // 6. `#2+` bigram boost after committing `香`:
        //    - Before `香`, `oi` ranks `["伐", "愛", "哀", "靄", "oi"]`.
        //    - After committing `香`, `oi` keeps `#1 = "伐"` locked and trailing `"oi"` (`EN`) intact,
        //      while boosting bigram target `"靄"` to `#2`!
        type_str(&mut sess, &mut rt, "oi");
        let before_bg = sess.snapshot(&rt, false);
        assert_eq!(before_bg.candidates, vec!["伐", "愛", "哀", "靄", "oi"]);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.finalize_commit(&mut rt, "香");
        type_str(&mut sess, &mut rt, "oi");
        let after_bg = sess.snapshot(&rt, false);
        assert_eq!(after_bg.candidates[0], "伐", "#1 exact Cangjie must stay locked under bigram boost");
        assert_eq!(after_bg.candidates[1], "靄", "bigram target 靄 must rise to #2 after 香");
        assert_eq!(after_bg.candidates.last().map(|s| s.as_str()), Some("oi"));
        assert_eq!(after_bg.candidate_annotations.last().map(|s| s.as_str()), Some("EN"));

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v113_blended_mixed_post_exact_cangjie_prefix_tail() {
        let root = std::env::temp_dir().join(format!(
            "kk_v113_blended_prefix_tail_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename cj5\n%cname 倉頡五代\n%selkey 123456789\n\
             %keyname begin\na 日\nb 月\nc 金\nd 木\ne 水\nf 火\ng 土\nh 竹\ni 戈\nj 十\nk 大\nl 中\nm 一\nn 弓\no 人\np 心\nq 手\nr 口\ns 尸\nt 廿\nu 山\nv 女\nw 田\nx 難\ny 卜\n%keyname end\n\
             %chardef begin\n\
             rrr 品\nrrrd 喿\nrrrd 噪\nrrrh 𠻝\nrrrj 嘽\nrrrr 碞\nrrrr 㗊\nrrrs 㗁\nrrru 喦\nrrru 嵒\n\
             tlw 苖\ntlwc 黄\ntlwv 蔞\n\
             abcaa 一\nabcab 二\nabcac 三\nabcad 四\nabcae 五\nabcaf 六\nabcag 七\nabcah 八\nabcai 九\nabcaj 十\nabcak 百\nabcal 千\nabcd 測\n\
             %chardef end\n",
        )
        .unwrap();
        let cj3_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename cj\n%cname 倉頡三代\n%selkey 123456789\n\
             %keyname begin\na 日\nb 月\nc 金\nd 木\ne 水\nf 火\ng 土\nh 竹\ni 戈\nj 十\nk 大\nl 中\nm 一\nn 弓\no 人\np 心\nq 手\nr 口\ns 尸\nt 廿\nu 山\nv 女\nw 田\nx 難\ny 卜\n%keyname end\n\
             %chardef begin\n\
             rrr 品\nrrrd 喿\nrrrd 噪\nrrrj 嘽\nrrrr 碞\nrrru 喦\nrrru 嵒\n\
             tlw 苖\ntlwc 黄\n\
             %chardef end\n",
        )
        .unwrap();
        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@CI:tlw".to_string(),
            vec![("銅鑼灣\t1".to_string(), -2.0f32, 0.0f32)],
        );
        unigrams.insert(
            "@E:but".to_string(),
            vec![("但係".to_string(), -1.5f32, 0.0f32)],
        );
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.1.3-test".to_string(),
            unigrams,
            bigrams: vec![("香".to_string(), "@C:wong".to_string(), "黄".to_string(), -0.10)],
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj3_cin, cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
             <key>PrimaryInputMethod</key><string>BlendedMixed</string>\n\
             </dict></plist>\n",
        )
        .unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.BlendedMixed.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
             <key>CangjieGeneration</key><string>5</string>\n\
             </dict></plist>\n",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh-HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let type_str = |sess: &mut EngineSession, rt: &mut EngineRuntime, s: &str| {
            for b in s.bytes() {
                let st = sess.handle_ov_key(rt, b as u32, 0, "");
                assert!(st.handled, "key '{}' should be handled in BlendedMixed", b as char);
            }
        };

        // 1. `rrr`: exact `#1 品` stays locked, Layer 3.5 appends all 9 BIG5-HKSCS prefix completions
        //    (up to cap 12, never truncated at 6), trailing `"rrr"` (`EN`) stays last,
        //    `Enter` commits `"rrr"` directly from Page 1, and `Space` flips 2-page list to Page 2.
        type_str(&mut sess, &mut rt, "rrr");
        let rrr_snap = sess.snapshot(&rt, false);
        assert_eq!(rrr_snap.all_candidates.first().map(|s| s.as_str()), Some("品"));
        for expected in ["品", "喿", "噪", "𠻝", "嘽", "碞", "㗊", "㗁", "喦", "嵒"] {
            assert!(
                rrr_snap.all_candidates.iter().any(|c| c == expected),
                "BlendedMixed 'rrr' must surface BIG5-HKSCS completion {expected}; got {:?}",
                rrr_snap.all_candidates
            );
        }
        assert_eq!(rrr_snap.all_candidates.last().map(|s| s.as_str()), Some("rrr"));
        let idx_zo = rrr_snap.candidates.iter().position(|c| c == "喿").unwrap();
        assert_eq!(rrr_snap.candidate_annotations[idx_zo], "rrrd (+木) · 倉");
        let ent = sess.handle_ov_key(&mut rt, KEY_RETURN, 0, "");
        assert_eq!(ent.committed_text, "rrr", "Enter from Page 1 must still commit raw ASCII 'rrr'");

        type_str(&mut sess, &mut rt, "rrr");
        let pg2 = sess.handle_ov_key(&mut rt, KEY_PAGE_DOWN, 0, "");
        assert_eq!(pg2.candidates.last().map(|s| s.as_str()), Some("rrr"));
        assert_eq!(pg2.candidate_annotations.last().map(|s| s.as_str()), Some("EN"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        type_str(&mut sess, &mut rt, "rrr");
        let sp = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(
            sp.candidate_visible && sp.current_page == 1 && sp.committed_text.is_empty(),
            "Default BlendedMixed Space (NextPage) on 2-page 'rrr' must flip to Page 2, got {:?}",
            sp
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        type_str(&mut sess, &mut rt, "rrr");
        let sel1 = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert_eq!(sel1.committed_text, "品", "Key '1' must commit locked #1 exact Cangjie '品'");

        // 2. `tlw`: `#1 苖` (exact CJ) and `#2 銅鑼灣` (Cantonese @CI:) strictly precede Layer 3.5 prefix tail,
        //    even when a strong preceding bigram (`香 -> 黄`) matches a Layer 3.5 prefix completion.
        type_str(&mut sess, &mut rt, "tlw");
        let tlw_snap = sess.snapshot(&rt, false);
        assert_eq!(tlw_snap.all_candidates.get(0).map(|s| s.as_str()), Some("苖"));
        assert_eq!(tlw_snap.all_candidates.get(1).map(|s| s.as_str()), Some("銅鑼灣"));
        let idx_wong = tlw_snap.all_candidates.iter().position(|c| c == "黄").unwrap();
        let idx_lau = tlw_snap.all_candidates.iter().position(|c| c == "蔞").unwrap();
        assert!(idx_wong > 1 && idx_lau > 1, "Layer 3.5 CJ prefix tail must stay after Cantonese 銅鑼灣");
        assert_eq!(tlw_snap.all_candidates.last().map(|s| s.as_str()), Some("tlw"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.finalize_commit(&mut rt, "香");
        type_str(&mut sess, &mut rt, "tlw");
        let tlw_bg_snap = sess.snapshot(&rt, false);
        assert_eq!(tlw_bg_snap.all_candidates.get(0).map(|s| s.as_str()), Some("苖"));
        assert_eq!(
            tlw_bg_snap.all_candidates.get(1).map(|s| s.as_str()),
            Some("銅鑼灣"),
            "Layer 3.5 prefix completion '黄' must NOT be hoisted ahead of Cantonese '銅鑼灣' by Step 5 bigram boost"
        );
        let idx_wong_bg = tlw_bg_snap.all_candidates.iter().position(|c| c == "黄").unwrap();
        assert!(idx_wong_bg > 1);
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 3. `abc` (`cj_exact_count == 0`): Layer 1b stays strictly capped at 6 results (no Layer 3.5 trigger).
        type_str(&mut sess, &mut rt, "abc");
        let abc_snap = sess.snapshot(&rt, false);
        let abc_cj_count = abc_snap
            .candidate_annotations
            .iter()
            .filter(|a| a.ends_with(" · 倉"))
            .count();
        assert_eq!(abc_cj_count, 6, "Layer 1b (cj_exact_count == 0) must keep its 6-item cap");
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        // 4. `but`: BIG5-HKSCS default stays intact and surfaces `但係`.
        type_str(&mut sess, &mut rt, "but");
        let but_snap = sess.snapshot(&rt, false);
        assert_eq!(but_snap.all_candidates.first().map(|s| s.as_str()), Some("但係"));
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v111_ovim_generic_prefix_gap_dead_key_guard_and_bigram_digit_context() {
        let root = std::env::temp_dir().join(format!(
            "kk_v111_generic_bigram_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let relaxhk_cin = CinTable::parse_str(
            "Generic-Relaxhk-cin",
            "%gen_inp\n%ename Relaxhk\n%cname 鬆馳耶魯\n%selkey 1234567890\n\
             %keyname begin\na a\nc c\ne e\ng g\nh h\ni i\nj j\nk k\nn n\no o\nq q\nr r\nu u\nv v\nz z\n%keyname end\n\
             %chardef begin\n\
             che 車\nche 且\ncheuk 桌\ncheung 長\ncheung 場\n\
             je 姐\njeuk 雀\njeung 章\njeung 張\n\
             ngo 我\nngo 餓\n\
             %chardef end\n",
        )
        .unwrap();
        let cj3_cin = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie\n%cname 倉頡三代\n%selkey 123456789\n\
             %keyname begin\no 人\ni 戈\n%keyname end\n\
             %chardef begin\noi 伐\n%chardef end\n",
        )
        .unwrap();
        let cj5_cin = CinTable::parse_str(
            "Generic-cj5-hk-cin",
            "%gen_inp\n%ename Cangjie5\n%cname 倉頡五代\n%selkey 123456789\n\
             %keyname begin\no 人\ni 戈\n%keyname end\n\
             %chardef begin\noi 伐\n%chardef end\n",
        )
        .unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@C:oi".to_string(),
            vec![
                ("愛".to_string(), -1.5, 0.0),
                ("哀".to_string(), -2.0, 0.0),
                ("靄".to_string(), -3.0, 0.0),
            ],
        );
        let bigrams = vec![("樓".to_string(), "@C:oi".to_string(), "靄".to_string(), -0.4)];
        let mut tc2sc_stage0 = BTreeMap::new();
        tc2sc_stage0.insert("樓".to_string(), "楼".to_string());

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.1.1-test".to_string(),
            unigrams,
            bigrams,
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0,
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![relaxhk_cin, cj3_cin, cj5_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>\
             <key>PrimaryInputMethod</key><string>Generic-Relaxhk-cin</string>\
             <key>EnableEnglishTranslation</key><string>false</string>\
             </dict></plist>",
        )
        .unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        // 1. Live prefix-gap continuity in Generic-Relaxhk-cin: 1-char non-exact `'c'` stays closed
        //    (preserving OVIMGeneric 1-key contract), while 2+ char `ch -> che -> cheu -> cheun -> cheung`
        //    must NEVER drop `candidate_visible` across intermediate zero-exact gaps (`cheu`, `cheun`).
        for (idx, b) in b"cheung".iter().enumerate() {
            let st = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            assert!(st.handled && !st.beep);
            if idx == 0 {
                assert!(!st.candidate_visible, "1-char non-exact 'c' should not open prefix fallback");
            } else {
                assert!(
                    st.candidate_visible && !st.candidates.is_empty(),
                    "Generic-Relaxhk-cin key '{}' (idx={idx}) must keep candidate window visible, got {:?}",
                    *b as char,
                    st
                );
            }
        }
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "長");

        // Selecting during a prefix gap (`cheu`) commits cleanly without polluting `generic_orders`.
        for (idx, b) in b"cheu".iter().enumerate() {
            let st = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
            if idx >= 1 {
                assert!(st.candidate_visible && !st.candidates.is_empty());
            }
        }
        let gap_pick = sess.handle_ov_key(&mut rt, b'1' as u32, 0, "");
        assert!(!gap_pick.committed_text.is_empty());
        assert!(
            !rt.user_cache
                .generic_orders
                .contains_key(&("Generic-Relaxhk-cin".to_string(), "cheu".to_string())),
            "prefix-gap selection must not pollute generic_candidate_order with non-exact key"
        );

        // 2. Idle dead letters (`i`, `q`, `r`, `v`, `z`) must beep in-place with empty buffer
        //    (preserving 1:1 test_ov_key bijection) so immediate `ngo` opens `[我, 餓]`.
        for &dead in b"iqrvz" {
            assert!(sess.test_ov_key(&mut rt, dead as u32, 0));
            let st = sess.handle_ov_key(&mut rt, dead as u32, 0, "");
            assert!(
                st.handled && st.beep && !sess.is_composing() && st.composing_text.is_empty(),
                "idle dead key '{}' must beep without entering dead buffer",
                dead as char
            );
        }
        for b in b"ngo" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let ngo_open = sess.snapshot(&rt, false);
        assert!(ngo_open.candidate_visible && ngo_open.candidates == vec!["我", "餓"]);

        // 3. Mid-word non-prefix typo (`ngo` + `h` -> `ngoh`) must beep in place while keeping
        //    `ngo` and `[我, 餓]` visible on screen!
        let typo_h = sess.handle_ov_key(&mut rt, b'h' as u32, 0, "");
        assert!(
            typo_h.handled
                && typo_h.beep
                && typo_h.composing_text == "ngo"
                && typo_h.candidate_visible
                && typo_h.candidates == vec!["我", "餓"],
            "non-prefix typo must beep in place without closing live candidate window: {typo_h:?}"
        );
        assert_eq!(sess.handle_ov_key(&mut rt, b'1' as u32, 0, "").committed_text, "我");

        // 4. CodeRabbit [CR-2], [CR-3], [CR-4]:
        //    (a) TC2SC converts `樓` -> `楼` in output/last_committed while unfiltered `adjacent_prev_raw_text`
        //        still triggers the `樓 -> 靄` bigram boost in BlendedMixed!
        assert!(rt.set_primary_input_method("BlendedMixed"));
        sess.activate(&mut rt);
        rt.set_simplified_chinese_enabled(true);
        let dir_commit = sess.commit_direct_text(&mut rt, "樓");
        assert_eq!(dir_commit.committed_text, "楼");
        for b in b"oi" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let tc2sc_bg = sess.snapshot(&rt, false);
        assert_eq!(tc2sc_bg.candidates[0], "伐");
        assert_eq!(
            tc2sc_bg.candidates[1], "靄",
            "TC2SC commit must preserve unfiltered Traditional bigram context (`樓` -> `靄`)"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");

        //    (b) Intervening passthrough key invalidates adjacent bigram context while keeping `repeat_last_commit`!
        let _ = sess.commit_direct_text(&mut rt, "樓");
        sess.note_passthrough_key(KEY_SPACE, 0);
        for b in b"oi" {
            let _ = sess.handle_ov_key(&mut rt, *b as u32, 0, "");
        }
        let after_pt = sess.snapshot(&rt, false);
        assert_eq!(
            after_pt.candidates[1], "愛",
            "passthrough Space must invalidate stale adjacent bigram context"
        );
        sess.handle_ov_key(&mut rt, KEY_ESC, 0, "");
        assert_eq!(sess.repeat_last_commit(&mut rt).committed_text, "楼");

        //    (c) `commit_direct_text` and `repeat_last_commit` reset `last_context_was_ascii_digit`.
        rt.set_simplified_chinese_enabled(false);
        sess.note_passthrough_key(b'5' as u32, 0);
        let _ = sess.commit_direct_text(&mut rt, "，");
        assert!(
            sess.test_ov_key(&mut rt, b'.' as u32, 0),
            "commit_direct_text nonempty commit must reset post-digit ASCII punctuation state"
        );
        sess.note_passthrough_key(b'5' as u32, 0);
        let _ = sess.repeat_last_commit(&mut rt);
        assert!(
            sess.test_ov_key(&mut rt, b'.' as u32, 0),
            "repeat_last_commit nonempty commit must reset post-digit ASCII punctuation state"
        );

        sess.deactivate(&mut rt);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v112_toggle_full_width_with_shift_space_default_and_reload() {
        let root = std::env::temp_dir().join(format!(
            "kk_test_v112_shift_space_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.1.2-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let mut rt = EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        assert!(
            !AppearanceSettings::default().toggle_full_width_with_shift_space,
            "AppearanceSettings::default must disable Shift+Space full-width toggle"
        );
        assert!(
            !rt.appearance_settings().toggle_full_width_with_shift_space,
            "fresh runtime must default ToggleFullWidthWithShiftSpace to false"
        );

        let plist_path = user_dir.join("com.keykeywin.KeyKey.plist");
        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>ToggleFullWidthWithShiftSpace</key><string>true</string>\n\
             </dict></plist>\n",
        )
        .unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, true));
        assert!(
            rt.appearance_settings().toggle_full_width_with_shift_space,
            "explicit ToggleFullWidthWithShiftSpace=true must load cleanly"
        );

        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>ToggleFullWidthWithShiftSpace</key><string>false</string>\n\
             </dict></plist>\n",
        )
        .unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, true));
        assert!(
            !rt.appearance_settings().toggle_full_width_with_shift_space,
            "explicit ToggleFullWidthWithShiftSpace=false must reload cleanly"
        );

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v114_associated_phrase_space_pages_and_single_page_passthrough() {
        let root = std::env::temp_dir().join(format!(
            "kk_test_v114_assoc_space_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let simplex_cin = CinTable::parse_str(
            "Generic-simplex-cin",
            "%gen_inp\n%ename Quick\n%cname 速成三代\n%selkey 123456789\n%keyname begin\nn 弓\nl 中\nh 竹\ni 戈\n%keyname end\n%chardef begin\nnl 心\nnl 陣\nhi 龍\nhi 凡\n%chardef end\n",
        )
        .unwrap();

        let mut assoc: BTreeMap<String, String> = BTreeMap::new();
        // Multi-page head (> 9 tails => 2 pages of 9 + 3 = 12).
        assoc.insert(
            "心".into(),
            "情,理,態,願,得,意,思,聲,動,跳,臟,血".into(),
        );
        // Single-page head (<= 9 tails => 1 page of 2).
        assoc.insert("龍".into(), "年,船".into());

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.1.4-test".to_string(),
            unigrams: BTreeMap::new(),
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc,
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![simplex_cin],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let plist_path = user_dir.join("com.keykeywin.KeyKey.plist");
        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>PrimaryInputMethod</key><string>Generic-simplex-cin</string>\n\
               <key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n\
             </dict></plist>\n",
        )
        .unwrap();

        let mut rt =
            EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        assert!(
            !rt.associated_phrase_space_pages(),
            "AssociatedPhraseSpacePages must default to false"
        );

        let mut sess = EngineSession::new();
        sess.activate(&mut rt);

        let trigger_heart = |sess: &mut EngineSession, rt: &mut EngineRuntime| {
            sess.clear();
            sess.handle_ov_key(rt, b'n' as u32, 0, "");
            sess.handle_ov_key(rt, b'l' as u32, 0, "");
            sess.handle_ov_key(rt, b'1' as u32, 0, "")
        };
        let trigger_dragon = |sess: &mut EngineSession, rt: &mut EngineRuntime| {
            sess.clear();
            sess.handle_ov_key(rt, b'h' as u32, 0, "");
            sess.handle_ov_key(rt, b'i' as u32, 0, "");
            sess.handle_ov_key(rt, b'1' as u32, 0, "")
        };

        // 1. Default false: bare Space on multi-page Associated popup dismisses and passes through,
        //    with exact test_ov_key == handle_ov_key.handled bijection.
        let s0 = trigger_heart(&mut sess, &mut rt);
        assert_eq!(s0.committed_text, "心");
        assert!(s0.candidate_visible && s0.page_count == 2 && s0.current_page == 0);
        let test_default = sess.test_ov_key(&mut rt, KEY_SPACE, 0);
        let res_default = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(test_default, res_default.handled);
        assert!(!res_default.handled, "default false must pass Space through");
        assert!(!res_default.candidate_visible, "default false must dismiss Associated popup");

        // 2. Opt-in true: bare Space on multi-page popup cycles 0 -> 1 -> 0; Shift+Space does not hijack.
        fs::write(
            &plist_path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>PrimaryInputMethod</key><string>Generic-simplex-cin</string>\n\
               <key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n\
               <key>AssociatedPhraseSpacePages</key><string>true</string>\n\
             </dict></plist>\n",
        )
        .unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, true));
        assert!(rt.associated_phrase_space_pages());

        let s1 = trigger_heart(&mut sess, &mut rt);
        assert!(s1.candidate_visible && s1.page_count == 2 && s1.current_page == 0);
        let test_p1 = sess.test_ov_key(&mut rt, KEY_SPACE, 0);
        let res_p1 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(test_p1, res_p1.handled);
        assert!(res_p1.handled && res_p1.candidate_visible && res_p1.current_page == 1);
        assert_eq!(res_p1.candidates[0], "跳");

        let test_wrap = sess.test_ov_key(&mut rt, KEY_SPACE, 0);
        let res_wrap = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(test_wrap, res_wrap.handled);
        assert!(res_wrap.handled && res_wrap.candidate_visible && res_wrap.current_page == 0);
        assert_eq!(res_wrap.candidates[0], "情");

        // Shift+Space must NOT be treated as Space page-cycling.
        assert!(!sess.test_ov_key(&mut rt, KEY_SPACE, MOD_SHIFT));
        let res_shift = sess.handle_ov_key(&mut rt, KEY_SPACE, MOD_SHIFT, "");
        assert!(!res_shift.handled && !res_shift.candidate_visible);

        // 3. Opt-in true on single-page popup (`page_count == 1`): dismisses and passes Space through
        //    so typing a normal space is never trapped.
        let s_single = trigger_dragon(&mut sess, &mut rt);
        assert_eq!(s_single.committed_text, "龍");
        assert!(s_single.candidate_visible && s_single.page_count == 1);
        let test_single = sess.test_ov_key(&mut rt, KEY_SPACE, 0);
        let res_single = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert_eq!(test_single, res_single.handled);
        assert!(
            !res_single.handled && !res_single.candidate_visible,
            "single-page Associated popup must dismiss and pass Space through even when AssociatedPhraseSpacePages=true"
        );

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v114_cantonese_inline_jyutping_annotations_extra_en_and_delete() {
        let root = std::env::temp_dir().join(format!(
            "kk_test_v114_canto_jyutping_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@C:haang".into(),
            vec![("行".into(), -2.0, 0.0), ("坑".into(), -3.0, 0.0)],
        );
        unigrams.insert(
            "@C:hong".into(),
            vec![("行".into(), -2.0, 0.0), ("康".into(), -3.0, 0.0)],
        );
        unigrams.insert("@C:aa".into(), vec![("阿".into(), -2.5, 0.0)]);
        unigrams.insert("@C:baa".into(), vec![("爸".into(), -2.5, 0.0)]);
        unigrams.insert("@C:aa-baa".into(), vec![("阿爸".into(), -1.5, 0.0)]);
        unigrams.insert("@CR:行".into(), vec![("haang4 hong4".into(), -1.0, 0.0)]);
        unigrams.insert("@CR:坑".into(), vec![("haang1".into(), -1.0, 0.0)]);
        unigrams.insert("@CR:康".into(), vec![("hong1".into(), -1.0, 0.0)]);
        unigrams.insert("@CR:阿".into(), vec![("aa3".into(), -1.0, 0.0)]);
        unigrams.insert("@CR:爸".into(), vec![("baa1".into(), -1.0, 0.0)]);
        unigrams.insert("@CP:aa-baa".into(), vec![("阿爸:34".into(), -1.0, 0.0)]);
        // English translation entry sharing raw ASCII `hong` to test `extra_en` coexistence.
        unigrams.insert("@E:hong".into(), vec![("香港公司".into(), -1.0, 0.0)]);

        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.1.4-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let general_plist = user_dir.join("com.keykeywin.KeyKey.plist");
        fs::write(
            &general_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n\
               <key>EnableEnglishTranslation</key><string>true</string>\n\
             </dict></plist>\n",
        )
        .unwrap();

        let canto_plist = user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist");
        fs::write(
            &canto_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>RomanizationScheme</key><string>Jyutping</string>\n\
             </dict></plist>\n",
        )
        .unwrap();

        let mut rt =
            EngineRuntime::initialize(data_dir, user_dir.clone(), "zh_HK".to_string()).unwrap();
        assert!(
            !rt.smart_cantonese_config().show_cantonese_pronunciation,
            "ShowCantonesePronunciation must default to false"
        );

        // 1. Default false: Cantonese choices carry empty annotations (only extra_en annotated if present).
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        for ch in "haang".chars() {
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        let snap_off = sess.snapshot(&rt, true);
        assert!(snap_off.candidate_visible);
        assert!(
            snap_off.candidate_annotations.is_empty(),
            "default false must not attach Jyutping annotations, got {:?}",
            snap_off.candidate_annotations
        );

        // 2. Enable ShowCantonesePronunciation=true: homograph `行` resolves to `haang4` on `haang`,
        //    and `hong4` on `hong` alongside `extra_en` (`hong · 英譯`).
        fs::write(
            &canto_plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
             <plist version=\"1.0\"><dict>\n\
               <key>RomanizationScheme</key><string>Jyutping</string>\n\
               <key>ShowCantonesePronunciation</key><string>true</string>\n\
             </dict></plist>\n",
        )
        .unwrap();
        assert!(rt.check_and_reload_config_if_needed(true, true));
        assert!(rt.smart_cantonese_config().show_cantonese_pronunciation);

        sess.clear();
        for ch in "haang".chars() {
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        let snap_haang = sess.snapshot(&rt, true);
        assert_eq!(snap_haang.candidates.len(), snap_haang.candidate_annotations.len());
        let idx_hang = snap_haang
            .candidates
            .iter()
            .position(|c| c == "行")
            .expect("`haang` must list `行`");
        assert_eq!(snap_haang.candidate_annotations[idx_hang], "haang4");

        // 3. Compound changed-tone `@CP:` (`aabaa` -> `阿爸` annotated `aa3 baa4`).
        sess.clear();
        for ch in "aabaa".chars() {
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        let snap_aaba = sess.snapshot(&rt, true);
        let idx_aaba = snap_aaba
            .candidates
            .iter()
            .position(|c| c == "阿爸")
            .expect("`aabaa` must list `阿爸`");
        assert_eq!(snap_aaba.candidate_annotations[idx_aaba], "aa3 baa4");

        // 4. Coexistence with `extra_en` AND preservation across `Ctrl+Backspace` candidate exclusion.
        sess.clear();
        for ch in "hong".chars() {
            sess.handle_ov_key(&mut rt, ch as u32, 0, "");
        }
        let snap_hong = sess.snapshot(&rt, true);
        assert_eq!(snap_hong.candidates.len(), snap_hong.candidate_annotations.len());
        let idx_hong_char = snap_hong
            .candidates
            .iter()
            .position(|c| c == "行")
            .expect("`hong` must list `行`");
        assert_eq!(snap_hong.candidate_annotations[idx_hong_char], "hong4");
        let idx_en = snap_hong
            .candidates
            .iter()
            .position(|c| c == "香港公司")
            .expect("`hong` must list English translation `香港公司`");
        assert_eq!(snap_hong.candidate_annotations[idx_en], "hong · 英譯");

        // Exclude highlighted #1 (`行`) via `Ctrl+Backspace` and verify annotations rebuild cleanly!
        let snap_after_del = sess.handle_ov_key(&mut rt, KEY_BACKSPACE, MOD_CTRL, "");
        assert!(snap_after_del.handled && snap_after_del.candidate_visible);
        assert_eq!(
            snap_after_del.candidates.len(),
            snap_after_del.candidate_annotations.len(),
            "annotations must stay length-aligned after candidate exclusion"
        );
        let idx_kang = snap_after_del
            .candidates
            .iter()
            .position(|c| c == "康")
            .expect("`康` must remain after excluding `行`");
        assert_eq!(snap_after_del.candidate_annotations[idx_kang], "hong1");
        let idx_en2 = snap_after_del
            .candidates
            .iter()
            .position(|c| c == "香港公司")
            .expect("`extra_en` must remain after excluding `行`");
        assert_eq!(snap_after_del.candidate_annotations[idx_en2], "hong · 英譯");

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v115_per_ime_space_key_independence_and_newyale_default_suppression() {
        use crate::klm::{build_klm_bytes, KlmBuildInput};
        let root = std::env::temp_dir().join(format!(
            "keykey_v115_per_ime_space_and_newyale_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let data_dir = root.join("data");
        let user_dir = root.join("user");
        fs::create_dir_all(data_dir.join("Databases")).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        unigrams.insert(
            "@C:ngo".into(),
            (0..14).map(|i| (format!("粵{i}"), -1.0 - (i as f32) * 0.1, 0.0)).collect(),
        );
        unigrams.insert(
            "@P:ni".into(),
            (0..14).map(|i| (format!("拼{i}"), -1.0 - (i as f32) * 0.1, 0.0)).collect(),
        );
        unigrams.insert("@P:zhuang".into(), vec![("裝".into(), -1.0, 0.0)]);
        unigrams.insert(
            "@E:forget".into(),
            (0..12).map(|i| (format!("英{i}"), -1.0 - (i as f32) * 0.1, 0.0)).collect(),
        );

        let cj3 = CinTable::parse_str(
            "Generic-cj-cin",
            "%gen_inp\n%ename Cangjie\n%cname 倉頡\n%selkey 123456789\n%keyname begin\nh 竹\nq 手\ni 戈\n%keyname end\n%chardef begin\nhqi 我\n%chardef end\n",
        )
        .unwrap();
        let newyale = CinTable::parse_str(
            "Generic-NewYale-cin",
            "%gen_inp\n%ename NewYale\n%cname 新耶魯\n%tcname 新耶魯\n%scname 新耶鲁\n%selkey 1234567890\n%auto_compose true\n%keyname begin\nn n\ng g\no o\nz z\na a\n%keyname end\n%chardef begin\nngo 我\nngo 餓\nngo 鵝\nngo 俄\nngo 哦\nngo 娥\nngo 訛\nngo 蛾\nngo 峨\nngo 卧\nngo 臥\nngo 峩\nzaa 𠻝\n%chardef end\n",
        )
        .unwrap();

        let klm_bytes = build_klm_bytes(&KlmBuildInput {
            version: "1.1.5-test".into(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: vec![cj3, newyale],
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(data_dir.join("Databases").join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        // 1. Fresh user (absent ModulesSuppressedFromUI): Generic-NewYale-cin is suppressed by default,
        //    while ReverseLookup-Generic-NewYale-cin and SmartCantonese rare-char lookup (`zaa` -> `𠻝`) stay active.
        let mut rt = EngineRuntime::initialize(data_dir.clone(), user_dir.clone(), "zh_HK".to_string())
            .expect("init rt");
        assert!(rt.available_input_methods().iter().find(|m| m.identifier == "Generic-NewYale-cin").unwrap().suppressed);
        assert!(rt.set_reverse_lookup("ReverseLookup-Generic-NewYale-cin"));
        assert!(rt.compute_reverse_lookup_tooltip("我", "Generic-cj-cin").contains("ngo"));
        let mut sess = EngineSession::new();
        sess.activate(&mut rt);
        for b in b"zaa" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert!(sess.snapshot(&rt, true).candidates.iter().any(|c| c == "𠻝"));
        sess.clear();

        // 2. Default Space=NextPage (false) & per-IME independence (`BlendedMixed`, `HanyuPinyin`, `SmartCantonese` + `english_fallback_keys`):
        let space_true = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string></dict></plist>";
        fs::write(
            user_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>BlendedMixed</string><key>EnableEnglishTranslation</key><string>true</string></dict></plist>",
        ).unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        sess.activate(&mut rt);

        // Fresh BlendedMixed defaults to Space=NextPage on multi-page `ngo`, while committing single-page `hqi` & `v1.1`.
        for b in b"ngo" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        let mix_p2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(mix_p2.candidate_visible && mix_p2.current_page == 1 && mix_p2.committed_text.is_empty());
        sess.clear();
        for b in b"hqi" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "我");
        for b in b"v1.1" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "v1.1");

        // Fresh SmartCantonese & HanyuPinyin also default to Space=NextPage (and `english_fallback_keys` follows active IM).
        assert!(rt.set_primary_input_method("SmartCantonese"));
        sess.activate(&mut rt);
        for b in b"ngo" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        let canto_p2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(canto_p2.candidate_visible && canto_p2.current_page == 1 && canto_p2.committed_text.is_empty());
        sess.clear();
        for b in b"forget" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        let en_fb_p2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(en_fb_p2.candidate_visible && en_fb_p2.current_page == 1 && en_fb_p2.committed_text.is_empty());
        sess.clear();

        assert!(rt.set_primary_input_method("HanyuPinyin"));
        sess.activate(&mut rt);
        for b in b"ni" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        let py_p2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(py_p2.candidate_visible && py_p2.current_page == 1 && py_p2.committed_text.is_empty());
        sess.clear();
        for b in b"zhuang" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "裝");

        // Opt-in SendCandidate (true) on BlendedMixed stays independent of SmartCantonese & HanyuPinyin.
        fs::write(user_dir.join("com.keykeywin.KeyKey.BlendedMixed.plist"), space_true).unwrap();
        assert!(rt.set_primary_input_method("BlendedMixed"));
        rt.check_and_reload_config_if_needed(true, true);
        sess.activate(&mut rt);
        for b in b"ngo" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "粵0");

        assert!(rt.set_primary_input_method("HanyuPinyin"));
        sess.activate(&mut rt);
        for b in b"ni" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        let py_still_p2 = sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "");
        assert!(py_still_p2.candidate_visible && py_still_p2.current_page == 1 && py_still_p2.committed_text.is_empty());
        sess.clear();

        fs::write(user_dir.join("com.keykeywin.KeyKey.HanyuPinyin.plist"), space_true).unwrap();
        rt.check_and_reload_config_if_needed(true, true);
        for b in b"ni" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "拼0");

        fs::write(user_dir.join("com.keykeywin.KeyKey.SmartCantonese.plist"), space_true).unwrap();
        assert!(rt.set_primary_input_method("SmartCantonese"));
        rt.check_and_reload_config_if_needed(true, true);
        sess.activate(&mut rt);
        for b in b"ngo" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert_eq!(sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text, "粵0");
        for b in b"forget" { sess.handle_ov_key(&mut rt, *b as u32, 0, ""); }
        assert!(!sess.handle_ov_key(&mut rt, KEY_SPACE, 0, "").committed_text.is_empty());
        sess.clear();

        // 3. Upgrade safety & explicit empty <array/> for Generic-NewYale-cin:
        let upg_dir = root.join("user_upg_ny");
        fs::create_dir_all(&upg_dir).unwrap();
        fs::write(
            upg_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>Generic-NewYale-cin</string></dict></plist>",
        ).unwrap();
        let rt_upg = EngineRuntime::initialize(data_dir.clone(), upg_dir, "zh_HK".to_string()).unwrap();
        assert_eq!(rt_upg.primary_input_method(), "Generic-NewYale-cin");
        assert!(!rt_upg.available_input_methods().iter().find(|m| m.identifier == "Generic-NewYale-cin").unwrap().suppressed);

        let explicit_dir = root.join("user_explicit_empty");
        fs::create_dir_all(&explicit_dir).unwrap();
        fs::write(
            explicit_dir.join("com.keykeywin.KeyKey.plist"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>PrimaryInputMethod</key><string>SmartCantonese</string><key>ModulesSuppressedFromUI</key><array/></dict></plist>",
        ).unwrap();
        let rt_exp = EngineRuntime::initialize(data_dir, explicit_dir, "zh_HK".to_string()).unwrap();
        assert!(!rt_exp.available_input_methods().iter().find(|m| m.identifier == "Generic-NewYale-cin").unwrap().suppressed);

        drop(rt_exp);
        drop(rt_upg);
        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v116_english_prefix_scan_192_and_four_tier_ordering() {
        let root = std::env::temp_dir().join(format!(
            "keykey_v116_en192_{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let data_dir = root.join("data");
        let db_dir = data_dir.join("Databases");
        let user_dir = root.join("user");
        fs::create_dir_all(&db_dir).unwrap();
        fs::create_dir_all(&user_dir).unwrap();

        let mut unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = BTreeMap::new();
        // 80 alphabetically earlier Tier-3 OMW `@E:com*` groups (exceeds old 48-group scan cap)
        for i in 0..80usize {
            let suffix = format!(
                "{}{}",
                (b'a' + (i / 26) as u8) as char,
                (b'a' + (i % 26) as u8) as char
            );
            unigrams.insert(
                format!("@E:comaa{suffix}"),
                vec![(format!("詞{i}"), -3.40, 0.0)],
            );
        }
        // High-priority Tier-1 curated entry sorting alphabetically AFTER those 80 groups.
        unigrams.insert("@E:computer".to_string(), vec![("電腦".to_string(), -1.10, 0.0)]);
        // 4-tier exact entry verifying strict Tier 1 > Tier 2 > Tier 3 > Tier 4 descending order.
        unigrams.insert(
            "@E:gas".to_string(),
            vec![
                ("煤氣".to_string(), -1.10, 0.0),
                ("氣體".to_string(), -1.19, 0.0),
                ("燃氣".to_string(), -2.55, 0.0),
                ("瓦斯".to_string(), -3.05, 0.0),
                ("氣".to_string(), -4.75, 0.0),
            ],
        );
        let klm_bytes = crate::klm::build_klm_bytes(&crate::klm::KlmBuildInput {
            version: "1.1.6-test".to_string(),
            unigrams,
            bigrams: Vec::new(),
            bpmf_fwd: BTreeMap::new(),
            bpmf_rev: BTreeMap::new(),
            assoc: BTreeMap::new(),
            tc2sc_stage0: BTreeMap::new(),
            tc2sc_stage1: BTreeMap::new(),
            system_cins: Vec::new(),
            canned_messages_xml: String::new(),
        })
        .unwrap();
        fs::write(db_dir.join("KeyKeyLexicon.klm"), klm_bytes).unwrap();

        let rt = EngineRuntime::initialize(data_dir, user_dir, "zh_HK".to_string()).unwrap();
        let pref_hits = rt.lookup_english_translation_candidates("com", true, 12);
        assert_eq!(
            pref_hits.first().map(|(t, k)| (t.as_str(), k.as_str())),
            Some(("電腦", "computer")),
            "192-group prefix scan must surface Tier-1 `computer -> 電腦` #1 past 80 earlier OMW groups"
        );
        let gas_hits = rt.lookup_english_translation_candidates("gas", false, 8);
        let gas_vals: Vec<&str> = gas_hits.iter().map(|(t, _)| t.as_str()).collect();
        assert_eq!(gas_vals, vec!["煤氣", "氣體", "燃氣", "瓦斯", "氣"]);

        drop(rt);
        let _ = fs::remove_dir_all(&root);
    }
}
