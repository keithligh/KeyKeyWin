//! Pure-Rust reproducible lexicon cooker (`KeyKeyDbCooker.exe`, MIT License).
//!
//! Merges strictly permissive 2026 Traditional Chinese & Cantonese sources (OpenVanilla MIT
//! `.cin` tables, McBopomofo MIT `BPMFBase.txt`/`BPMFMappings.txt`/`phrase.occ`/`exclusion.txt`,
//! OpenFormosa CC0-1.0 `bigrams.tsv`, OpenCC Apache-2.0 `t2s`, YuetYam CC0-1.0 Cantonese/Stroke,
//! Rime Cantonese CC-BY-4.0, and Jackchows Cangjie5 HK MIT) into BOTH:
//!   1. `KeyKey.db` (via Windows 11 inbox `winsqlite3.dll`, compatible with all tools/tests)
//!   2. `KeyKeyLexicon.klm` (`"KKLM2026"` zero-copy `MapViewOfFile` binary lexicon).

use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

mod english_lexicon;

use keykey_engine::cantonese::{
    jyutping_bases_to_onset_code, split_jyutping_syllable, CANTONESE_ANCHOR_PREFIX,
    CANTONESE_KEY_PREFIX, CANTONESE_PHRASE_TONES_PREFIX, CANTONESE_REV_PREFIX,
    CANTONESE_TONED_PREFIX,
};
use keykey_engine::cin::CinTable;
use keykey_engine::klm::{write_klm_file, KlmBuildInput, LexiconStore, ENGLISH_KEY_PREFIX};
use keykey_engine::mandarin::{
    is_single_syllable_key, is_special_lexicon_key, parse_validated_reading_qstring,
    BopomofoSyllable, KeyboardLayout,
};
use keykey_engine::pinyin::{
    bopomofo_syllable_to_canonical_pinyin, format_pinyin_diacritic, parse_pinyin_syllable_diacritic,
    split_pinyin_syllable_ascii, PINYIN_KEY_PREFIX, PINYIN_REV_PREFIX, PINYIN_TONED_PREFIX,
};
use keykey_engine::tc2sc;
use keykey_engine::win_ffi::{normalize_nfc, SqliteDb, StepResult};

struct CookerArgs {
    output_db: PathBuf,
    version: String,
    klm_out: PathBuf,
    openvanilla_dir: Option<PathBuf>,
    mcbopomofo_dir: Option<PathBuf>,
    openformosa_bigrams: Option<PathBuf>,
    opencc_dir: Option<PathBuf>,
    cantonese_dir: Option<PathBuf>,
    unihan_dir: Option<PathBuf>,
    english_dir: Option<PathBuf>,
}

fn parse_args() -> Result<CookerArgs, String> {
    let args: Vec<String> = env::args().skip(1).collect();
    let mut positional: Vec<String> = Vec::new();
    let mut klm_out: Option<PathBuf> = None;
    let mut openvanilla_dir: Option<PathBuf> = None;
    let mut mcbopomofo_dir: Option<PathBuf> = None;
    let mut openformosa_bigrams: Option<PathBuf> = None;
    let mut opencc_dir: Option<PathBuf> = None;
    let mut cantonese_dir: Option<PathBuf> = None;
    let mut unihan_dir: Option<PathBuf> = None;
    let mut english_dir: Option<PathBuf> = None;

    let mut i = 0usize;
    while i < args.len() {
        match args[i].as_str() {
            "--klm-out" => {
                i += 1;
                klm_out = Some(PathBuf::from(args.get(i).ok_or("missing --klm-out value")?));
            }
            "--openvanilla-dir" => {
                i += 1;
                openvanilla_dir = Some(PathBuf::from(
                    args.get(i).ok_or("missing --openvanilla-dir value")?,
                ));
            }
            "--mcbopomofo-dir" => {
                i += 1;
                mcbopomofo_dir = Some(PathBuf::from(
                    args.get(i).ok_or("missing --mcbopomofo-dir value")?,
                ));
            }
            "--openformosa-bigrams" => {
                i += 1;
                openformosa_bigrams = Some(PathBuf::from(
                    args.get(i).ok_or("missing --openformosa-bigrams value")?,
                ));
            }
            "--opencc-dir" => {
                i += 1;
                opencc_dir = Some(PathBuf::from(
                    args.get(i).ok_or("missing --opencc-dir value")?,
                ));
            }
            "--cantonese-dir" => {
                i += 1;
                cantonese_dir = Some(PathBuf::from(
                    args.get(i).ok_or("missing --cantonese-dir value")?,
                ));
            }
            "--unihan-dir" => {
                i += 1;
                unihan_dir = Some(PathBuf::from(
                    args.get(i).ok_or("missing --unihan-dir value")?,
                ));
            }
            "--english-dir" => {
                i += 1;
                english_dir = Some(PathBuf::from(
                    args.get(i).ok_or("missing --english-dir value")?,
                ));
            }
            other => positional.push(other.to_string()),
        }
        i += 1;
    }

    if positional.is_empty() {
        return Err(
            "Usage: KeyKeyDbCooker <output_db> [version] [--klm-out <klm>] [--openvanilla-dir <dir>] [--mcbopomofo-dir <dir>] [--openformosa-bigrams <tsv>] [--opencc-dir <dir>] [--cantonese-dir <dir>] [--unihan-dir <dir>] [--english-dir <dir>]"
                .to_string(),
        );
    }

    let output_db = PathBuf::from(&positional[0]);
    let version = positional
        .get(1)
        .cloned()
        .unwrap_or_else(|| concat!(env!("CARGO_PKG_VERSION"), "-win11-2026").to_string());
    let klm_out = klm_out.unwrap_or_else(|| {
        output_db
            .parent()
            .unwrap_or_else(|| Path::new("."))
            .join("KeyKeyLexicon.klm")
    });

    Ok(CookerArgs {
        output_db,
        version,
        klm_out,
        openvanilla_dir,
        mcbopomofo_dir,
        openformosa_bigrams,
        opencc_dir,
        cantonese_dir,
        unihan_dir,
        english_dir,
    })
}

fn is_cjk_char(ch: char) -> bool {
    let u = ch as u32;
    (0x4E00..=0x9FFF).contains(&u)
        || (0x3400..=0x4DBF).contains(&u)
        || (0xF900..=0xFAFF).contains(&u)
        || (0x20000..=0x323AF).contains(&u)
}

fn contains_legacy_brand(s: &str) -> bool {
    s.contains("奇摩") || s.to_ascii_lowercase().contains("yahoo")
}

fn insert_unigram_max(
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    qstring: &str,
    current: &str,
    prob: f32,
    backoff: f32,
) {
    if qstring.is_empty() {
        return;
    }
    let entry = unigrams.entry(qstring.to_string()).or_default();
    entry
        .entry(current.to_string())
        .and_modify(|e| {
            if prob > e.0 {
                e.0 = prob;
                e.1 = backoff;
            }
        })
        .or_insert((prob, backoff));
}

fn insert_unigram_floor(
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    qstring: &str,
    current: &str,
    min_prob: f32,
    backoff: f32,
) {
    if qstring.is_empty() {
        return;
    }
    let entry = unigrams.entry(qstring.to_string()).or_default();
    entry
        .entry(current.to_string())
        .and_modify(|e| {
            if e.0 < min_prob {
                e.0 = min_prob;
                if e.1 == 0.0 {
                    e.1 = backoff;
                }
            }
        })
        .or_insert((min_prob, backoff));
}

fn insert_bigram_max(
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
    full_q: &str,
    prev: &str,
    curr_q: &str,
    curr: &str,
    prob: f32,
) {
    if prev.is_empty() || curr_q.is_empty() || curr.is_empty() {
        return;
    }
    let key = (prev.to_string(), curr_q.to_string(), curr.to_string());
    bigrams
        .entry(key)
        .and_modify(|e| {
            if prob > e.1 {
                e.0 = full_q.to_string();
                e.1 = prob;
            }
        })
        .or_insert_with(|| (full_q.to_string(), prob));
}

fn merge_mcbopomofo_corpus(
    dir: &Path,
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) -> Result<(), String> {
    let base_path = dir.join("BPMFBase.txt");
    let map_path = dir.join("BPMFMappings.txt");
    let occ_path = dir.join("phrase.occ");
    let excl_path = dir.join("exclusion.txt");
    if !base_path.is_file() || !map_path.is_file() || !occ_path.is_file() {
        println!(
            "[KeyKeyDbCooker] Notice: McBopomofo directory {} missing core files; skipping MIT enrichment",
            dir.display()
        );
        return Ok(());
    }

    // 1. Parse phrase.occ
    let occ_text = fs::read_to_string(&occ_path).map_err(|e| format!("read phrase.occ: {e}"))?;
    let mut occ_map: HashMap<String, i64> = HashMap::with_capacity(200_000);
    for line in occ_text.lines() {
        let trimmed = line.trim_start_matches('\u{FEFF}').trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let mut parts = trimmed.split_whitespace();
        let (Some(phrase), Some(cnt_s)) = (parts.next(), parts.next()) else {
            continue;
        };
        if let Ok(cnt) = cnt_s.parse::<i64>() {
            *occ_map.entry(phrase.to_string()).or_insert(0) += cnt;
        }
    }

    // 2. Subtract exclusion.txt pairs
    if excl_path.is_file() {
        if let Ok(excl_text) = fs::read_to_string(&excl_path) {
            for line in excl_text.lines() {
                let trimmed = line.trim_start_matches('\u{FEFF}').trim();
                if trimmed.is_empty() || trimmed.starts_with('#') {
                    continue;
                }
                let mut parts = trimmed.split('\t');
                let (Some(target), Some(sub)) = (parts.next(), parts.next()) else {
                    continue;
                };
                let sub_cnt = occ_map.get(sub.trim()).copied().unwrap_or(0);
                if sub_cnt > 0 {
                    if let Some(t) = occ_map.get_mut(target.trim()) {
                        *t = (*t - sub_cnt).max(0);
                    }
                }
            }
        }
    }

    // 3. McBopomofo frequency_builder.py normalization: fscale = 2.7
    let mut norm: f64 = 0.0;
    for (phrase, &cnt) in &occ_map {
        if cnt <= 0 {
            continue;
        }
        let clen = phrase.chars().count().clamp(1, 8) as i32;
        norm += 2.7f64.powi(clen - 1) * (cnt as f64);
    }
    if norm < 1.0 {
        norm = 1.0;
    }

    let score_for = |phrase: &str, char_len: usize| -> f32 {
        let occ = occ_map.get(phrase).copied().unwrap_or(0);
        let eff = if occ > 0 { occ as f64 } else { 0.5 };
        let clen = char_len.clamp(1, 8) as i32;
        let scaled = 2.7f64.powi(clen - 1) * eff;
        (scaled / norm).log10().clamp(-9.5, -0.05) as f32
    };

    // 4. Ingest BPMFBase.txt (single characters)
    let base_text = fs::read_to_string(&base_path).map_err(|e| format!("read BPMFBase.txt: {e}"))?;
    let mut added_chars = 0usize;
    for line in base_text.lines() {
        let trimmed = line.trim_start_matches('\u{FEFF}').trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let parts: Vec<&str> = trimmed.split_whitespace().collect();
        if parts.len() < 2 {
            continue;
        }
        let ch = parts[0];
        let syl = BopomofoSyllable::from_composed_string(parts[1]);
        if syl.is_empty() {
            continue;
        }
        let q = syl.absolute_order_string();
        let sc = score_for(ch, 1);
        insert_unigram_max(unigrams, &q, ch, sc, -0.30);
        added_chars += 1;
    }

    // 5. Ingest BPMFMappings.txt (multi-syllable phrases) + extract high-confidence compound bigrams
    let map_text =
        fs::read_to_string(&map_path).map_err(|e| format!("read BPMFMappings.txt: {e}"))?;
    let mut added_phrases = 0usize;
    let mut derived_bigrams: Vec<(i64, String, String, String, String, f32)> = Vec::new();

    for line in map_text.lines() {
        let trimmed = line.trim_start_matches('\u{FEFF}').trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let parts: Vec<&str> = trimmed.split_whitespace().collect();
        if parts.len() < 3 {
            continue;
        }
        let phrase = parts[0];
        if contains_legacy_brand(phrase) {
            continue;
        }
        let chars: Vec<char> = phrase.chars().collect();
        let syl_tokens = &parts[1..];
        if chars.len() < 2 || chars.len() > 6 || syl_tokens.len() != chars.len() {
            continue;
        }
        let mut q_parts: Vec<String> = Vec::with_capacity(syl_tokens.len());
        let mut ok = true;
        for &tok in syl_tokens {
            let syl = BopomofoSyllable::from_composed_string(tok);
            if syl.is_empty() {
                ok = false;
                break;
            }
            q_parts.push(syl.absolute_order_string());
        }
        if !ok {
            continue;
        }
        let full_q: String = q_parts.concat();
        let sc = score_for(phrase, chars.len());
        insert_unigram_max(unigrams, &full_q, phrase, sc, -0.25);
        added_phrases += 1;

        // Compound-derived contextual bigrams (noise floor: occ >= 15, pure CJK, 3..=4 chars)
        let phrase_occ = occ_map.get(phrase).copied().unwrap_or(0);
        if phrase_occ >= 15
            && (chars.len() == 3 || chars.len() == 4)
            && chars.iter().all(|&c| is_cjk_char(c))
        {
            let splits: &[(usize, usize)] = if chars.len() == 3 {
                &[(2, 1), (1, 2)]
            } else {
                &[(2, 2)]
            };
            for &(l1, _l2) in splits {
                let w1: String = chars[..l1].iter().collect();
                let w2: String = chars[l1..].iter().collect();
                let c_w1 = occ_map.get(&w1).copied().unwrap_or(0);
                if c_w1 < 15 {
                    continue;
                }
                let q1: String = q_parts[..l1].concat();
                let q2: String = q_parts[l1..].concat();
                let cond_prob = ((phrase_occ as f64) / (c_w1.max(phrase_occ) as f64))
                    .log10()
                    .clamp(-3.5, -0.15) as f32;
                derived_bigrams.push((phrase_occ, format!("{q1} {q2}"), w1, q2, w2, cond_prob));
            }
        }
    }

    // Keep top 45,000 highest-occurrence compound bigrams to maintain compact KLM size & crisp precision.
    derived_bigrams.sort_by(|a, b| b.0.cmp(&a.0));
    derived_bigrams.truncate(45_000);
    let mut added_bigrams = 0usize;
    for (_, full_q, w1, q2, w2, prob) in derived_bigrams {
        insert_bigram_max(bigrams, &full_q, &w1, &q2, &w2, prob);
        added_bigrams += 1;
    }

    println!(
        "[KeyKeyDbCooker] Merged McBopomofo (MIT): {added_chars} base chars, {added_phrases} phrases, {added_bigrams} compound bigrams"
    );
    Ok(())
}

/// Pass 1 (and Post-Cantonese Pass): Region-neutral archaic & Simplified-leakage glyph guard.
/// Caps unambiguous archaic/Simplified corpus leaks (`喫`, `个`, `爲`, `僞`, `衆`) strictly
/// below standard Traditional counterparts (`吃`, `個`, `為`, `偽`, `眾`) within the same
/// `qstring` bucket (margin = -1.25 log10 = 17.8x), while preserving all Hong Kong
/// Traditional Chinese standard forms (`裏`, `着`, `羣`, `啓`, `峯`, `污`, `衞`, `綫`, `邨`,
/// `滙`, `恒`, `麪`, `菓`, `鈎`) completely untouched.
fn apply_archaic_variant_guard(
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    only_cantonese: bool,
) {
    const ARCHAIC_PAIRS: &[(char, char)] = &[
        ('喫', '吃'),
        ('个', '個'),
        ('爲', '為'),
        ('僞', '偽'),
        ('衆', '眾'),
    ];
    let mut archaic_to_std: HashMap<char, char> = HashMap::new();
    for &(src, dst) in ARCHAIC_PAIRS {
        archaic_to_std.insert(src, dst);
    }

    let mut demoted = 0usize;
    for (q, vals) in unigrams.iter_mut() {
        let is_canto =
            q.starts_with(CANTONESE_KEY_PREFIX) || q.starts_with(CANTONESE_TONED_PREFIX);
        if only_cantonese {
            if !is_canto || vals.len() < 2 {
                continue;
            }
        } else if is_special_lexicon_key(q) || vals.len() < 2 {
            continue;
        }
        let mut caps: Vec<(String, f32)> = Vec::new();
        for (cand, &(prob, _)) in vals.iter() {
            let mapped: String = cand
                .chars()
                .map(|c| archaic_to_std.get(&c).copied().unwrap_or(c))
                .collect();
            if mapped != *cand {
                if let Some(&(std_prob, _)) = vals.get(&mapped) {
                    let cap = (std_prob - 1.25).max(-9.5);
                    if prob > cap {
                        caps.push((cand.clone(), cap));
                    }
                }
            }
        }
        for (cand, cap) in caps {
            if let Some(e) = vals.get_mut(&cand) {
                e.0 = cap;
                demoted += 1;
            }
        }
    }
    let scope = if only_cantonese {
        "Cantonese @C:/@CT:"
    } else {
        "Mandarin"
    };
    println!(
        "[KeyKeyDbCooker] Archaic/Simplified-leak guard ({scope}): {} rules, {demoted} entries capped",
        archaic_to_std.len()
    );
}

/// Pass 3: Cap combinatorial 3+ char Chinese numeral sequences and `[stem + 的/了/嗎/呢/吧]`
/// suffix fragments so they do not steal syllables across boundaries or bury lexicalized words.
fn apply_combinatorial_fragment_cap(
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
) {
    const NUMERALS: &str = "一二三四五六七八九十百千萬億零〇";
    const SUFFIX_PARTICLES: &[char] = &['的', '了', '嗎', '呢', '吧'];

    // Snapshot stem/particle scores read-only first so we can mutate cleanly.
    let mut updates: Vec<(String, String, f32)> = Vec::new();
    for (q, vals) in unigrams.iter() {
        if is_special_lexicon_key(q) || q.starts_with("@C") || q.len() < 6 || q.len() % 2 != 0 {
            continue;
        }
        let max_non_numeral = vals
            .iter()
            .filter(|(c, _)| !c.chars().all(|ch| NUMERALS.contains(ch)))
            .map(|(_, &(p, _))| p)
            .fold(f32::NEG_INFINITY, f32::max);

        for (cand, &(prob, _)) in vals {
            let chars: Vec<char> = cand.chars().collect();
            if chars.len() < 3 || chars.len() * 2 != q.len() {
                continue;
            }
            if chars.iter().all(|&ch| NUMERALS.contains(ch)) {
                let cap = if max_non_numeral.is_finite() {
                    (max_non_numeral - 0.5).clamp(-9.2, -5.8)
                } else {
                    -5.8
                };
                if prob > cap {
                    updates.push((q.clone(), cand.clone(), cap));
                }
                continue;
            }
            let last_ch = *chars.last().unwrap();
            if SUFFIX_PARTICLES.contains(&last_ch) {
                let stem_q = &q[..q.len() - 2];
                let part_q = &q[q.len() - 2..];
                let stem: String = chars[..chars.len() - 1].iter().collect();
                let part = last_ch.to_string();
                if let (Some(&(stem_p, _)), Some(&(part_p, _))) = (
                    unigrams.get(stem_q).and_then(|m| m.get(&stem)),
                    unigrams.get(part_q).and_then(|m| m.get(&part)),
                ) {
                    let cap = (stem_p + part_p - 0.55).clamp(-9.2, -4.5);
                    if prob > cap {
                        updates.push((q.clone(), cand.clone(), cap));
                    }
                }
            }
        }
    }

    let count = updates.len();
    for (q, cand, cap) in updates {
        if let Some(e) = unigrams.get_mut(&q).and_then(|m| m.get_mut(&cand)) {
            e.0 = e.0.min(cap);
        }
    }
    println!("[KeyKeyDbCooker] Pass 3 (combinatorial fragment/numeral cap): {count} entries capped");
}

/// Pass 3a: Ensure curated MIT Traditional Chinese everyday words (`周長`, `坦白`)
/// rank cleanly above rare/homophone alternatives without any legacy seed blob.
fn seed_curated_mandarin_phrases(
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
) {
    if let Some(q) = parse_validated_reading_qstring("ㄓㄡ,ㄔㄤˊ", 2, true) {
        let floor = unigrams
            .get(&q)
            .and_then(|vals| vals.get("週長"))
            .map(|&(p, _)| (p + 0.25).min(-0.20).max(-3.85))
            .unwrap_or(-3.85);
        insert_unigram_floor(unigrams, &q, "周長", floor, -0.25);
    }
    if let Some(q) = parse_validated_reading_qstring("ㄊㄢˇ,ㄅㄞˊ", 2, true) {
        insert_unigram_floor(unigrams, &q, "坦白", -3.85, -0.25);
    }
}

/// Pass 4a: Seed curated MIT Traditional Chinese homophone collocations (`做/作`,
/// `再/在`, `反映/反應`, `啟事/啟示`, `權利/權力`, `紀錄/記錄`, `在職進修`, `程式設計`).
fn seed_homophone_bigrams(
    unigrams: &BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    bpmf_rev: &BTreeMap<String, Vec<String>>,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) {
    const HOMOPHONE_BIGRAMS: &[(&str, &str, &str)] = &[
        // 做 vs 作
        ("做", "ㄐㄩㄝˊ,ㄉㄧㄥˋ", "決定"),
        ("做", "ㄕˋ", "事"),
        ("做", "ㄘㄞˋ", "菜"),
        ("做", "ㄈㄢˋ", "飯"),
        ("做", "ㄏㄠˇ", "好"),
        ("做", "ㄨㄢˊ", "完"),
        ("做", "ㄉㄠˋ", "到"),
        ("做", "ㄔㄨ", "出"),
        ("做", "ㄍㄨㄥ,ㄎㄜˋ", "功課"),
        ("作", "ㄧㄝˋ", "業"),
        ("作", "ㄆㄧㄣˇ", "品"),
        ("作", "ㄐㄧㄚ", "家"),
        ("作", "ㄩㄥˋ", "用"),
        ("作", "ㄓㄢˋ", "戰"),
        ("作", "ㄅㄧˋ", "弊"),
        ("作", "ㄨㄟˊ", "為"),
        ("作", "ㄑㄩˇ", "曲"),
        ("作", "ㄨㄣˊ", "文"),
        // 再 vs 在
        ("請", "ㄗㄞˋ", "再"),
        ("別", "ㄗㄞˋ", "再"),
        ("不", "ㄗㄞˋ", "再"),
        ("會", "ㄗㄞˋ", "再"),
        ("要", "ㄗㄞˋ", "再"),
        ("先", "ㄗㄞˋ", "再"),
        ("再", "ㄐㄧㄢˋ", "見"),
        ("再", "ㄘˋ", "次"),
        ("再", "ㄕㄨㄛ", "說"),
        ("再", "ㄙㄢ", "三"),
        ("再", "ㄉㄨˋ", "度"),
        ("再", "ㄌㄞˊ", "來"),
        ("在", "ㄐㄧㄚ", "家"),
        ("在", "ㄔㄤˇ", "場"),
        ("在", "ㄒㄧㄢˋ", "線"),
        ("在", "ㄓˊ", "職"),
        ("在", "ㄩˊ", "於"),
        ("在", "ㄧˋ", "意"),
        ("在", "ㄧˋ,ㄑㄧˇ", "一起"),
        ("在", "ㄋㄚˇ", "哪"),
        ("在", "ㄓㄜˋ", "這"),
        ("在", "ㄋㄚˋ", "那"),
        ("在職", "ㄐㄧㄣˋ,ㄒㄧㄡ", "進修"),
        // 反映 vs 反應
        ("適當", "ㄉㄧˋ", "地"),
        ("地", "ㄈㄢˇ,ㄧㄥˋ", "反映"),
        ("如實", "ㄈㄢˇ,ㄧㄥˋ", "反映"),
        ("向", "ㄈㄢˇ,ㄧㄥˋ", "反映"),
        ("意見", "ㄈㄢˇ,ㄧㄥˋ", "反映"),
        ("化學", "ㄈㄢˇ,ㄧㄥˋ", "反應"),
        ("過敏", "ㄈㄢˇ,ㄧㄥˋ", "反應"),
        ("連鎖", "ㄈㄢˇ,ㄧㄥˋ", "反應"),
        // 啟事 vs 啟示, 權利 vs 權力, 紀錄 vs 記錄
        ("尋人", "ㄑㄧˇ,ㄕˋ", "啟事"),
        ("徵人", "ㄑㄧˇ,ㄕˋ", "啟事"),
        ("道歉", "ㄑㄧˇ,ㄕˋ", "啟事"),
        ("保障", "ㄑㄩㄢˊ,ㄌㄧˋ", "權利"),
        ("公民", "ㄑㄩㄢˊ,ㄌㄧˋ", "權利"),
        ("濫用", "ㄑㄩㄢˊ,ㄌㄧˋ", "權力"),
        ("政治", "ㄑㄩㄢˊ,ㄌㄧˋ", "權力"),
        ("世界", "ㄐㄧˋ,ㄌㄨˋ", "紀錄"),
        ("刷新", "ㄐㄧˋ,ㄌㄨˋ", "紀錄"),
        ("破", "ㄐㄧˋ,ㄌㄨˋ", "紀錄"),
    ];

    let mut added = 0usize;
    for &(prev, curr_reading, curr_text) in HOMOPHONE_BIGRAMS {
        let Some(curr_q) =
            parse_validated_reading_qstring(curr_reading, curr_text.chars().count(), true)
        else {
            continue;
        };
        if !unigrams
            .get(&curr_q)
            .map(|m| m.contains_key(curr_text))
            .unwrap_or(false)
        {
            continue;
        }
        // Best-effort prev_q for KeyKey.db full_q column (KLM indexes by (prev, curr_q, curr)).
        let prev_q: String = prev
            .chars()
            .filter_map(|c| bpmf_rev.get(&c.to_string()).and_then(|v| v.first()).cloned())
            .collect();
        let full_q = if prev_q.is_empty() {
            curr_q.clone()
        } else {
            format!("{prev_q} {curr_q}")
        };
        insert_bigram_max(bigrams, &full_q, prev, &curr_q, curr_text, -0.60);
        added += 1;
    }
    println!("[KeyKeyDbCooker] Pass 4a (curated homophone bigrams): {added} rows");
}

/// Pass 4b: Prune dangling and Class-A/B weak noise bigrams, and anchor surviving contextual
/// bigrams relative to the target `curr_q` top unigram so homophone disambiguation wins reliably.
fn calibrate_and_prune_bigrams(
    unigrams: &BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) {
    let before = bigrams.len();
    let mut grouped: BTreeMap<(String, String), Vec<(String, String, f32, f32)>> = BTreeMap::new();

    for ((prev, cq, curr), (full_q, raw_prob)) in std::mem::take(bigrams) {
        if contains_legacy_brand(&prev) || contains_legacy_brand(&curr) {
            continue;
        }
        // Drop dangling targets and weak noise below -3.2.
        if raw_prob < -3.2 {
            continue;
        }
        let Some(curr_bucket) = unigrams.get(&cq) else {
            continue;
        };
        let Some(&(curr_uni, _)) = curr_bucket.get(&curr) else {
            continue;
        };
        grouped
            .entry((prev, cq))
            .or_default()
            .push((curr, full_q, raw_prob, curr_uni));
    }

    let mut kept = BTreeMap::new();
    for ((prev, cq), mut cands) in grouped {
        let top_uni = unigrams
            .get(&cq)
            .map(|m| m.values().map(|&(p, _)| p).fold(f32::NEG_INFINITY, f32::max))
            .unwrap_or(-3.5);
        cands.sort_by(|a, b| {
            b.2.partial_cmp(&a.2)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| b.3.partial_cmp(&a.3).unwrap_or(std::cmp::Ordering::Equal))
                .then_with(|| a.0.cmp(&b.0))
        });
        cands.truncate(2);
        for (rank, (curr, full_q, raw_prob, _curr_uni)) in cands.into_iter().enumerate() {
            let margin = if rank == 0 { 0.35 } else { 0.10 };
            let calibrated = if raw_prob >= -2.2 {
                raw_prob.max(top_uni + margin).clamp(-4.5, -0.15)
            } else {
                raw_prob.max(top_uni + (margin - 0.15)).clamp(-4.8, -0.20)
            };
            kept.insert((prev.clone(), cq.clone(), curr), (full_q, calibrated));
        }
    }
    let after = kept.len();
    *bigrams = kept;
    println!(
        "[KeyKeyDbCooker] Pass 4b (bigram prune & unigram-anchored calibration): {before} -> {after} rows"
    );
}

fn merge_openformosa_bigrams(
    tsv_path: &Path,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) -> Result<(), String> {
    if !tsv_path.is_file() {
        return Ok(());
    }
    let content =
        fs::read_to_string(tsv_path).map_err(|e| format!("read openformosa bigrams: {e}"))?;
    let mut added = 0usize;
    for line in content.lines() {
        let trimmed = line.trim_start_matches('\u{FEFF}').trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let cols: Vec<&str> = trimmed.split('\t').collect();
        if cols.len() < 4 {
            continue;
        }
        let full_q = cols[0].trim();
        let prev = cols[1].trim();
        let curr = cols[2].trim();
        let prob = cols[3].trim().parse::<f32>().unwrap_or(-1.2);
        let curr_q = full_q.rsplit(' ').next().unwrap_or(full_q).trim();
        if !prev.is_empty() && !curr_q.is_empty() && !curr.is_empty() {
            insert_bigram_max(bigrams, full_q, prev, curr_q, curr, prob);
            added += 1;
        }
    }
    println!("[KeyKeyDbCooker] Merged OpenFormosa (CC0-1.0) bigrams: {added} rows");
    Ok(())
}

fn seed_offline_fallback_if_needed(
    openvanilla_dir: Option<&Path>,
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) -> Result<(), String> {
    let total_existing: usize = unigrams.values().map(|m| m.len()).sum();
    let needs_offline = total_existing < 1000;

    // Special BOS / EOS / UNK markers
    insert_unigram_max(unigrams, "!", "", -99.0, 0.0);
    insert_unigram_max(unigrams, "$", "", -1.5, 0.0);
    insert_unigram_max(unigrams, "*", "", -8.0, 0.0);

    // Essential everyday phrases guarantee high-confidence offline & online ranking.
    const ESSENTIAL: &[(&str, &str)] = &[
        ("你好", "ㄋㄧˇ,ㄏㄠˇ"), ("您好", "ㄋㄧㄣˊ,ㄏㄠˇ"), ("謝謝", "ㄒㄧㄝˋ,ㄒㄧㄝ˙"),
        ("香港", "ㄒㄧㄤ,ㄍㄤˇ"), ("九龍", "ㄐㄧㄡˇ,ㄌㄨㄥˊ"), ("廣東話", "ㄍㄨㄤˇ,ㄉㄨㄥ,ㄏㄨㄚˋ"),
        ("台灣", "ㄊㄞˊ,ㄨㄢ"), ("臺灣", "ㄊㄞˊ,ㄨㄢ"), ("台北", "ㄊㄞˊ,ㄅㄟˇ"),
        ("輸入法", "ㄕㄨ,ㄖㄨˋ,ㄈㄚˇ"), ("中文", "ㄓㄨㄥ,ㄨㄣˊ"), ("電腦", "ㄉㄧㄢˋ,ㄋㄠˇ"),
        ("我們", "ㄨㄛˇ,ㄇㄣ˙"), ("他們", "ㄊㄚ,ㄇㄣ˙"), ("什麼", "ㄕㄜˊ,ㄇㄜ˙"),
        ("可以", "ㄎㄜˇ,ㄧˇ"), ("沒有", "ㄇㄟˊ,ㄧㄡˇ"), ("知道", "ㄓ,ㄉㄠˋ"),
        ("現在", "ㄒㄧㄢˋ,ㄗㄞˋ"), ("今天", "ㄐㄧㄣ,ㄊㄧㄢ"), ("明天", "ㄇㄧㄥˊ,ㄊㄧㄢ"),
        ("朋友", "ㄆㄥˊ,ㄧㄡˇ"), ("時間", "ㄕˊ,ㄐㄧㄢ"), ("問題", "ㄨㄣˋ,ㄊㄧˊ"),
        ("系統", "ㄒㄧˋ,ㄊㄨㄥˇ"), ("測試", "ㄘㄜˋ,ㄕˋ"), ("視窗", "ㄕˋ,ㄔㄨㄤ"),
        ("注音", "ㄓㄨˋ,ㄧㄣ"), ("倉頡", "ㄘㄤ,ㄐㄧㄝˊ"), ("設定", "ㄕㄜˋ,ㄉㄧㄥˋ"),
        ("決定", "ㄐㄩㄝˊ,ㄉㄧㄥˋ"), ("坦白", "ㄊㄢˇ,ㄅㄞˊ"), ("周長", "ㄓㄡ,ㄔㄤˊ"),
    ];
    for &(phrase, reading) in ESSENTIAL {
        if let Some(q) = parse_validated_reading_qstring(reading, phrase.chars().count(), true) {
            insert_unigram_floor(unigrams, &q, phrase, -3.4, -0.25);
        }
    }

    if !needs_offline {
        return Ok(());
    }

    if let Some(dir) = openvanilla_dir {
        let bpmf_path = dir.join("bpmf.cin");
        if bpmf_path.is_file() {
            println!("[KeyKeyDbCooker] Running offline LM fallback from OpenVanilla bpmf.cin (MIT)...");
            let bpmf_text =
                fs::read_to_string(&bpmf_path).map_err(|e| format!("read bpmf.cin: {e}"))?;
            let mut key_rank: HashMap<String, usize> = HashMap::new();
            let mut in_chardef = false;

            for raw in bpmf_text.lines() {
                let line = raw.trim();
                if line.starts_with("%chardef") {
                    in_chardef = line.ends_with("begin");
                    continue;
                }
                if !in_chardef || line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let mut parts = line.split_whitespace();
                let (Some(k), Some(v)) = (parts.next(), parts.next()) else {
                    continue;
                };
                if k.starts_with('_') {
                    continue;
                }
                let syl = KeyboardLayout::Standard.syllable_from_key_sequence(k);
                if syl.is_empty() {
                    continue;
                }
                let abs = syl.absolute_order_string();
                let r = key_rank.entry(abs.clone()).or_insert(0);
                let prob = -2.2 - 0.12 * ((*r).min(40) as f32);
                *r += 1;
                insert_unigram_max(unigrams, &abs, v, prob, -0.30);
            }
            return Ok(());
        }
    }

    println!("[KeyKeyDbCooker] Running pure-Rust MIT offline fallback LM...");
    const OFFLINE_CHARS: &[(&str, &str)] = &[
        ("你", "ㄋㄧˇ"), ("好", "ㄏㄠˇ"), ("我", "ㄨㄛˇ"), ("們", "ㄇㄣ˙"),
        ("他", "ㄊㄚ"), ("中", "ㄓㄨㄥ"), ("文", "ㄨㄣˊ"), ("香", "ㄒㄧㄤ"),
        ("港", "ㄍㄤˇ"), ("吃", "ㄔ"), ("個", "ㄍㄜˋ"), ("為", "ㄨㄟˊ"),
        ("這", "ㄓㄜˋ"), ("裡", "ㄌㄧˇ"), ("做", "ㄗㄨㄛˋ"), ("作", "ㄗㄨㄛˋ"),
        ("在", "ㄗㄞˋ"), ("再", "ㄗㄞˋ"), ("請", "ㄑㄧㄥˇ"), ("說", "ㄕㄨㄛ"),
        ("家", "ㄐㄧㄚ"), ("周", "ㄓㄡ"), ("長", "ㄔㄤˊ"), ("坦", "ㄊㄢˇ"),
        ("白", "ㄅㄞˊ"), ("一", "ㄧ"), ("二", "ㄦˋ"), ("三", "ㄙㄢ"),
        ("人", "ㄖㄣˊ"), ("大", "ㄉㄚˋ"), ("日", "ㄖˋ"), ("月", "ㄩㄝˋ"),
    ];
    for &(ch, reading) in OFFLINE_CHARS {
        if let Some(q) = parse_validated_reading_qstring(reading, 1, true) {
            insert_unigram_max(unigrams, &q, ch, -2.4, -0.30);
        }
    }
    if let (Some(q1), Some(q2)) = (
        parse_validated_reading_qstring("ㄗㄨㄛˋ", 1, true),
        parse_validated_reading_qstring("ㄐㄩㄝˊ,ㄉㄧㄥˋ", 2, true),
    ) {
        insert_bigram_max(bigrams, &format!("{q1} {q2}"), "做", &q2, "決定", -0.60);
    }
    if let (Some(q1), Some(q2)) = (
        parse_validated_reading_qstring("ㄑㄧㄥˇ", 1, true),
        parse_validated_reading_qstring("ㄗㄞˋ", 1, true),
    ) {
        insert_bigram_max(bigrams, &format!("{q1} {q2}"), "請", &q2, "再", -0.60);
    }

    Ok(())
}

fn load_bpmf_tables_and_punctuations(
    openvanilla_dir: Option<&Path>,
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
) -> Result<(CinTable, BTreeMap<String, Vec<String>>, BTreeMap<String, Vec<String>>), String> {
    let raw_ext = if let Some(dir) = openvanilla_dir {
        let ext_path = dir.join("bpmf-ext.cin");
        if ext_path.is_file() {
            fs::read_to_string(&ext_path).map_err(|e| format!("read bpmf-ext.cin: {e}"))?
        } else {
            build_offline_bpmf_cin_str()
        }
    } else {
        build_offline_bpmf_cin_str()
    };

    // Transform Standard-layout keys in %chardef to 2-byte absolute_order_string.
    let mut transformed = String::with_capacity(raw_ext.len());
    let mut in_chardef = false;
    for line in raw_ext.lines() {
        let trimmed = line.trim();
        if trimmed.starts_with("%chardef") {
            in_chardef = trimmed.ends_with("begin");
            transformed.push_str(trimmed);
            transformed.push('\n');
            continue;
        }
        if in_chardef && !trimmed.is_empty() && !trimmed.starts_with('#') {
            let parts: Vec<&str> = trimmed.split_whitespace().collect();
            if parts.len() >= 2 {
                if is_private_use_tofu(parts[1]) {
                    continue;
                }
                if parts[0].starts_with('_') {
                    transformed.push_str(parts[0]);
                    transformed.push(' ');
                    transformed.push_str(parts[1]);
                    transformed.push('\n');
                } else {
                    let syl = KeyboardLayout::Standard.syllable_from_key_sequence(parts[0]);
                    if !syl.is_empty() {
                        transformed.push_str(&syl.absolute_order_string());
                        transformed.push(' ');
                        transformed.push_str(parts[1]);
                        transformed.push('\n');
                    }
                }
                continue;
            }
        }
        transformed.push_str(line);
        transformed.push('\n');
    }

    let mut bpmf_table = CinTable::parse_str("Mandarin-bpmf-cin", &transformed)?;
    let mut bpmf_fwd: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut bpmf_rev: BTreeMap<String, Vec<String>> = BTreeMap::new();

    // Parse raw transformed chardef lines directly to preserve case-sensitive 2-byte abs keys!
    in_chardef = false;
    bpmf_table.entries.clear();
    bpmf_table.reverse.clear();
    for line in transformed.lines() {
        let trimmed = line.trim();
        if trimmed.starts_with("%chardef") {
            in_chardef = trimmed.ends_with("begin");
            continue;
        }
        if !in_chardef || trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let parts: Vec<&str> = trimmed.split_whitespace().collect();
        if parts.len() < 2 {
            continue;
        }
        let k = parts[0].to_string();
        let v = parts[1].to_string();
        if is_private_use_tofu(&v) {
            continue;
        }
        bpmf_table.entries.entry(k.clone()).or_default().push(v.clone());
        bpmf_fwd.entry(k.clone()).or_default().push(v.clone());
        if is_single_syllable_key(&k) {
            let rev = bpmf_rev.entry(v).or_default();
            if !rev.contains(&k) {
                rev.push(k);
            }
        }
    }

    // Layer MIT OpenVanilla `punctuations.cin` (or offline fallback) into Mandarin-bpmf-cin AND unigrams
    let punct_text = if let Some(dir) = openvanilla_dir {
        let punct_path = dir.join("punctuations.cin");
        if punct_path.is_file() {
            fs::read_to_string(&punct_path).map_err(|e| format!("read punctuations.cin: {e}"))?
        } else {
            build_offline_punctuations_cin_str()
        }
    } else {
        build_offline_punctuations_cin_str()
    };
    let mut in_p = false;
    let mut rank_counter: HashMap<String, usize> = HashMap::new();
    for raw in punct_text.lines() {
        let line = raw.trim();
        if line.starts_with("%chardef") {
            in_p = line.ends_with("begin");
            continue;
        }
        if !in_p || line.is_empty() || line.starts_with('#') {
            continue;
        }
        let parts: Vec<&str> = line.split_whitespace().collect();
        if parts.len() < 2 {
            continue;
        }
        let k = parts[0].to_string();
        let v = parts[1].to_string();
        if is_private_use_tofu(&v) {
            continue;
        }
        bpmf_table.entries.entry(k.clone()).or_default().push(v.clone());
        bpmf_fwd.entry(k.clone()).or_default().push(v.clone());

        if k.starts_with("_punctuation_") || k.starts_with("_ctrl_") {
            let r = rank_counter.entry(k.clone()).or_insert(0);
            let prob = -1.0 - 0.01 * (*r as f32);
            *r += 1;
            insert_unigram_max(unigrams, &k, &v, prob, 0.0);
        }
    }

    // Layer layout-agnostic unshifted `,`/`.`/`;` and standard Ctrl+<punct> Chinese punctuation shortcuts.
    // OpenVanilla `punctuations.cin` defines shifted/bracket `_punctuation_*` and `_ctrl_opt_*` keys;
    // adding `_punctuation_,`/`.`/`;` restores unshifted Chinese punctuation on `HanyuPinyin`, `Hsu`,
    // and `ETen26` (`Standard` and `ETen` check `is_valid_key` first so their phonetic keys are unaffected),
    // and adding `_ctrl_*` preserves `Ctrl+,` / `Ctrl+.` / `Ctrl+;` / etc.
    const EXTRA_PUNCT_BINDINGS: &[(&str, &str)] = &[
        ("_punctuation_,", "，"),
        ("_punctuation_.", "。"),
        ("_punctuation_;", "；"),
        ("_ctrl_,", "，"),
        ("_ctrl_.", "。"),
        ("_ctrl_;", "；"),
        ("_ctrl_:", "："),
        ("_ctrl_'", "、"),
        ("_ctrl_\"", "、"),
        ("_ctrl_?", "？"),
        ("_ctrl_[", "「"),
        ("_ctrl_]", "」"),
        ("_ctrl_<", "《"),
        ("_ctrl_>", "》"),
    ];
    for &(k, v) in EXTRA_PUNCT_BINDINGS {
        let entry = bpmf_table.entries.entry(k.to_string()).or_default();
        if !entry.iter().any(|x| x == v) {
            entry.push(v.to_string());
        }
        let fwd = bpmf_fwd.entry(k.to_string()).or_default();
        if !fwd.iter().any(|x| x == v) {
            fwd.push(v.to_string());
        }
        let r = rank_counter.entry(k.to_string()).or_insert(0);
        let prob = -1.0 - 0.01 * (*r as f32);
        *r += 1;
        insert_unigram_max(unigrams, k, v, prob, 0.0);
    }

    Ok((bpmf_table, bpmf_fwd, bpmf_rev))
}

fn build_offline_bpmf_cin_str() -> String {
    let mut s = String::from(
        "%gen_inp\n%ename bpmf\n%cname 注音\n%selkey 123456789\n%keyname begin\n\
         1 ㄅ\n2 ㄉ\n3 ˇ\n4 ˋ\n5 ㄓ\n6 ˊ\n7 ˙\n8 ㄚ\n9 ㄞ\n0 ㄢ\n- ㄦ\n\
         q ㄆ\nw ㄊ\ne ㄍ\nr ㄐ\nt ㄔ\ny ㄗ\nu ㄧ\ni ㄛ\no ㄟ\np ㄣ\n\
         a ㄇ\ns ㄋ\nd ㄎ\nf ㄑ\ng ㄕ\nh ㄘ\nj ㄨ\nk ㄜ\nl ㄠ\n; ㄤ\n\
         z ㄈ\nx ㄌ\nc ㄏ\nv ㄒ\nb ㄖ\nn ㄙ\nm ㄩ\n, ㄝ\n. ㄡ\n/ ㄥ\n\
         %keyname end\n%chardef begin\n\
         su3 你\ncl3 好\nji3 我\na/7 們\nw8 他\n5j/ 中\nj/6 文\nvu; 香\ne;3 港\n\
         t 吃\nek4 個\njo6 為\n5k4 這\nxu3 裡\nyji4 做\nyji4 作\ny94 在\ny94 再\n\
         fu/3 請\ngji 說\nru8 家\n5. 周\nt;6 長\nw03 坦\n196 白\nu 一\n-4 二\nn0 三\n\
         bp6 人\n284 大\nb4 日\nm,4 月\nrm,6 決\n2u/4 定\n\
         %chardef end\n",
    );
    s.shrink_to_fit();
    s
}

fn build_offline_punctuations_cin_str() -> String {
    String::from(
        "%gen_inp\n%ename punctuations\n%cname 標點符號\n%selkey 123456789\n\
         %keyname begin\n%keyname end\n%chardef begin\n\
         _punctuation_, ，\n_punctuation_. 。\n\
         _punctuation_; ；\n_punctuation_: ：\n\
         _punctuation_? ？\n_punctuation_! ！\n\
         _punctuation_' ’\n_punctuation_\" 、\n\
         _punctuation_[ 「\n_punctuation_] 」\n\
         _punctuation_{ 『\n_punctuation_} 』\n\
         _punctuation_( （\n_punctuation_) ）\n\
         _punctuation_< ，\n_punctuation_> 。\n\
         _punctuation_\\ 、\n_punctuation_~ ～\n\
         _punctuation_` ‘\n\
         %chardef end\n",
    )
}

fn load_tc2sc_maps(
    opencc_dir: Option<&Path>,
) -> (BTreeMap<String, String>, BTreeMap<String, String>) {
    let mut stage0 = BTreeMap::new();
    let mut stage1 = BTreeMap::new();

    if let Some(dir) = opencc_dir {
        if let Ok(s) = fs::read_to_string(dir.join("TWVariantsRevPhrases.txt")) {
            tc2sc::parse_opencc_dict_into(&s, &mut stage0);
        }
        if let Ok(s) = fs::read_to_string(dir.join("TSPhrases.txt")) {
            tc2sc::parse_opencc_dict_into(&s, &mut stage1);
        }
        if let Ok(s) = fs::read_to_string(dir.join("TSCharacters.txt")) {
            tc2sc::parse_opencc_dict_into(&s, &mut stage1);
        }
        println!(
            "[KeyKeyDbCooker] Loaded OpenCC t2s (Apache-2.0): stage0={} stage1={}",
            stage0.len(),
            stage1.len()
        );
    }

    if stage1.is_empty() {
        tc2sc::seed_builtin_fallback_tc2sc(&mut stage1);
        println!(
            "[KeyKeyDbCooker] Using built-in offline TC2SC fallback ({} mappings)",
            stage1.len()
        );
    }
    (stage0, stage1)
}

fn contains_unsolicited_assoc_profanity(word: &str) -> bool {
    const FILTERED_SUBSTRS: &[&str] = &[
        "撚", "鳩", "柒", "屌", "閪", "尻", "𨳒", "𨳊", "𨶙", "𨳍", "𠳖",
        "老母", "老豆", "老竇", "仆街", "冚家", "死未", "戇", "蠢冇",
        "他媽", "媽的", "靠北", "死開", "去死",
    ];
    FILTERED_SUBSTRS.iter().any(|&s| word.contains(s))
}

fn is_colloquial_excluded_from_written(phrase: &str) -> bool {
    const SPOKEN_CHARS: &[char] = &[
        '哋', '唔', '咪', '咁', '囉', '吓', '偈', '𨋢', '掂', '嘢', '咗', '啲', '嘅', '喺', '冇',
        '嚟', '畀', '俾', '晒', '啩', '喎', '吖', '㗎', '咩', '佢', '揾', '搵', '諗', '睇', '攞',
        '拎', '撳', '噏', '唞', '嗌', '嗰',
    ];
    if phrase.chars().any(|c| SPOKEN_CHARS.contains(&c)) {
        return true;
    }
    const SPOKEN_SUBSTRS: &[&str] = &[
        "點解", "點樣", "點算", "點知", "點會", "點去", "點做", "邊個", "邊度", "邊處", "執笠",
        "埋單", "收工", "吹水", "傾計", "搞錯", "公仔",
    ];
    if SPOKEN_SUBSTRS.iter().any(|&s| phrase.contains(s)) {
        return true;
    }
    const TRAILING_PARTICLES: &[char] = &[
        '呀', '啦', '啊', '吧', '呢', '喔', '嘛', '囉', '喎', '㗎', '吖', '喇', '嘞', '噉',
    ];
    if let Some(last) = phrase.chars().last() {
        if TRAILING_PARTICLES.contains(&last) {
            return true;
        }
    }
    false
}

fn build_associated_phrases(
    unigrams: &BTreeMap<String, BTreeMap<String, (f32, f32)>>,
) -> BTreeMap<String, String> {
    const ASSOC_MAX_TAILS_PER_HEAD: usize = 72;
    const WRITTEN_MAND_FLOOR: f32 = -7.50;

    // Curated core Hong Kong Cantonese colloquial continuations placed strictly ahead of
    // statistical phrases so everyday HK starters (`唔`, `冇`, `傾`, `埋`, `執`, `搭`, `睇`, etc.)
    // surface authentic Cantonese continuations on Shift+1..9 across every input method.
    const HK_ASSOC_ANCHORS: &[(&str, &[&str])] = &[
        ("唔", &["該", "該晒", "係", "好", "知", "駛", "緊要", "好意思", "同"]),
        ("冇", &["問題", "嘢", "事", "計", "所謂", "辦法"]),
        ("係", &["咪", "咁", "唔係", "囉", "呀"]),
        ("睇", &["吓", "戲", "唔到", "醫生", "見", "法"]),
        ("傾", &["偈", "計", "談"]),
        ("埋", &["單", "嚟", "去"]),
        ("執", &["笠", "嘢", "生"]),
        ("搭", &["𨋢", "車", "鐵"]),
        ("搞", &["掂", "笑", "錯"]),
        ("靚", &["仔", "女", "湯"]),
        ("茶", &["餐廳", "樓", "葉", "記"]),
        ("香", &["港", "港人", "水"]),
        ("港", &["人", "鐵", "島", "幣", "九"]),
    ];

    let mut by_head: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut seen: HashSet<(String, String)> = HashSet::new();
    for &(head_str, tails) in HK_ASSOC_ANCHORS {
        let head = head_str.to_string();
        let list = by_head.entry(head.clone()).or_default();
        for &tail_str in tails {
            let tail = tail_str.to_string();
            if list.len() < ASSOC_MAX_TAILS_PER_HEAD && seen.insert((head.clone(), tail.clone())) {
                list.push(tail);
            }
        }
    }

    // Dual-mode associated_phrases cooking:
    //   1) Default Cantonese Everyday (`<head>`): unified written Traditional Chinese (`> -6.50`)
    //      + Hong Kong Cantonese (`@C:` > -6.20) scoring, keeping `HK_ASSOC_ANCHORS` first and
    //      preserving exact v1.0.25 Cantonese rankings.
    //   2) Traditional Written Chinese (`@W:<head>`): built strictly from non-`@` written
    //      Traditional Chinese `unigrams` (`> -7.50`, preserving leading-`_` 79x79 Bopomofo keys
    //      via `is_special_lexicon_key`) + `+0.30` shared-HK dictionary (`canto_best`) boost +
    //      `-0.45` non-lexical `兒`-hua penalty, excluding Cantonese vernacular characters,
    //      colloquial compounds (e.g. `執笠`, keeping formal `斗笠`), and trailing particles.
    let mut canto_best: HashMap<String, f32> = HashMap::new();
    let mut mand_best: HashMap<String, f32> = HashMap::new();
    let mut written_mand_best: HashMap<String, f32> = HashMap::new();
    for (q, vals) in unigrams {
        let is_canto = q.starts_with(CANTONESE_KEY_PREFIX) && !q.starts_with("@C:@ny:");
        if !is_canto && is_special_lexicon_key(q) {
            continue;
        }
        let min_floor = if is_canto { -6.20f32 } else { WRITTEN_MAND_FLOOR };
        for (cur, &(prob, _)) in vals {
            if prob <= min_floor
                || contains_legacy_brand(cur)
                || contains_unsolicited_assoc_profanity(cur)
            {
                continue;
            }
            let chars: Vec<char> = cur.chars().collect();
            if chars.len() >= 2
                && chars.len() <= 5
                && chars.iter().all(|&c| is_cjk_char(c))
            {
                if is_canto {
                    canto_best
                        .entry(cur.clone())
                        .and_modify(|p| {
                            if prob > *p {
                                *p = prob;
                            }
                        })
                        .or_insert(prob);
                } else {
                    if prob > -6.50f32 {
                        mand_best
                            .entry(cur.clone())
                            .and_modify(|p| {
                                if prob > *p {
                                    *p = prob;
                                }
                            })
                            .or_insert(prob);
                    }
                    if !is_colloquial_excluded_from_written(cur) {
                        written_mand_best
                            .entry(cur.clone())
                            .and_modify(|p| {
                                if prob > *p {
                                    *p = prob;
                                }
                            })
                            .or_insert(prob);
                    }
                }
            }
        }
    }

    let mut unique_phrases: HashSet<String> =
        HashSet::with_capacity(canto_best.len() + mand_best.len());
    unique_phrases.extend(canto_best.keys().cloned());
    unique_phrases.extend(mand_best.keys().cloned());

    let mut all_phrases: Vec<(f32, usize, String)> = unique_phrases
        .into_iter()
        .map(|phrase| {
            let cp = canto_best.get(&phrase).copied();
            let mp = mand_best.get(&phrase).copied();
            let base = cp
                .unwrap_or(f32::NEG_INFINITY)
                .max(mp.unwrap_or(f32::NEG_INFINITY));
            let both_bonus = match (cp.is_some(), mp.is_some()) {
                (true, true) => 0.25f32,
                (true, false) => 0.05f32,
                _ => 0.0f32,
            };
            let char_len = phrase.chars().count();
            let len_adj = match char_len {
                2 => 0.15f32,
                3 => 0.0f32,
                _ => -0.15f32,
            };
            (base + both_bonus + len_adj, char_len, phrase)
        })
        .collect();
    all_phrases.sort_by(|a, b| {
        b.0.partial_cmp(&a.0)
            .unwrap_or(std::cmp::Ordering::Equal)
            .then_with(|| a.1.cmp(&b.1))
            .then_with(|| a.2.cmp(&b.2))
    });

    for (_, _, phrase) in all_phrases {
        let mut chars = phrase.chars();
        let Some(head_ch) = chars.next() else {
            continue;
        };
        let tail: String = chars.collect();
        if tail.is_empty() {
            continue;
        }
        let head = head_ch.to_string();
        let list = by_head.entry(head.clone()).or_default();
        if list.len() < ASSOC_MAX_TAILS_PER_HEAD && seen.insert((head, tail.clone())) {
            list.push(tail);
        }
    }

    let mut written_phrases: Vec<(f32, usize, String)> = written_mand_best
        .into_iter()
        .map(|(phrase, mp)| {
            let hk_shared_bonus = if canto_best.contains_key(&phrase) {
                0.30f32
            } else {
                0.0f32
            };
            let erhua_penalty = if phrase.ends_with('兒')
                && !matches!(
                    phrase.as_str(),
                    "嬰兒"
                        | "兒童"
                        | "幼兒"
                        | "兒女"
                        | "兒子"
                        | "女兒"
                        | "胎兒"
                        | "孤兒"
                        | "小兒"
                        | "新生兒"
                        | "健兒"
                        | "寵兒"
                ) {
                -0.45f32
            } else {
                0.0f32
            };
            let char_len = phrase.chars().count();
            let len_adj = match char_len {
                2 => 0.20f32,
                3 => 0.0f32,
                _ => -0.20f32,
            };
            (mp + hk_shared_bonus + erhua_penalty + len_adj, char_len, phrase)
        })
        .collect();
    written_phrases.sort_by(|a, b| {
        b.0.partial_cmp(&a.0)
            .unwrap_or(std::cmp::Ordering::Equal)
            .then_with(|| a.1.cmp(&b.1))
            .then_with(|| a.2.cmp(&b.2))
    });

    for (_, _, phrase) in written_phrases {
        let mut chars = phrase.chars();
        let Some(head_ch) = chars.next() else {
            continue;
        };
        let tail: String = chars.collect();
        if tail.is_empty() {
            continue;
        }
        let head_key = format!("@W:{head_ch}");
        let list = by_head.entry(head_key.clone()).or_default();
        if list.len() < ASSOC_MAX_TAILS_PER_HEAD && seen.insert((head_key, tail.clone())) {
            list.push(tail);
        }
    }

    by_head
        .into_iter()
        .map(|(h, tails)| (h, tails.join(",")))
        .collect()
}

fn build_cangjie_keynames() -> BTreeMap<String, String> {
    const PAIRS: &[(&str, &str)] = &[
        ("a", "日"), ("b", "月"), ("c", "金"), ("d", "木"), ("e", "水"), ("f", "火"),
        ("g", "土"), ("h", "竹"), ("i", "戈"), ("j", "十"), ("k", "大"), ("l", "中"),
        ("m", "一"), ("n", "弓"), ("o", "人"), ("p", "心"), ("q", "手"), ("r", "口"),
        ("s", "尸"), ("t", "廿"), ("u", "山"), ("v", "女"), ("w", "田"), ("x", "難"),
        ("y", "卜"), ("z", "重"),
    ];
    PAIRS
        .iter()
        .map(|&(k, v)| (k.to_string(), v.to_string()))
        .collect()
}

fn build_stroke5_keynames() -> BTreeMap<String, String> {
    const PAIRS: &[(&str, &str)] = &[
        ("h", "一"),
        ("w", "一"),
        ("j", "一"),
        ("s", "丨"),
        ("k", "丨"),
        ("p", "丿"),
        ("a", "丿"),
        ("l", "丿"),
        ("n", "丶"),
        ("d", "丶"),
        ("u", "丶"),
        ("z", "乛"),
        ("i", "乛"),
    ];
    PAIRS
        .iter()
        .map(|&(k, v)| (k.to_string(), v.to_string()))
        .collect()
}

/// Everyday Hong Kong HKSCS / colloquial characters that must NOT be penalized as rare non-BMP / Ext-A glyphs.
fn is_common_hk_hkscs_char(ch: char) -> bool {
    matches!(
        ch,
        '𨋢' | '邨' | '埗' | '鰂' | '鱲' | '𠵱' | '𡃁' | '𥄫' | '𠮶' | '𠺢' | '𡁵' | '𠳖' | '𡄯'
            | '嘅' | '佢' | '唔' | '咗' | '啲' | '嘢' | '嚟' | '俾' | '嗰' | '喺' | '咁' | '噉'
            | '乜' | '咩' | '哋' | '呢' | '晒' | '掂' | '呃' | '噃' | '喎' | '囉' | '㗎' | '啫'
            | '啩' | '咪' | '揀' | '搵' | '睇' | '畀'
    )
}

/// Normalizes prescriptive archaic/benzi forms in YuetYam (`yuetyam_jyutping.txt`) to everyday
/// Hong Kong standard written Cantonese while strictly preserving character count == syllable count.
fn normalize_hk_yuetyam_word(word: &str) -> String {
    let mut s = word
        .replace("細\u{21014}", "細路")
        .replace("\u{20C96}個", "依個")
        .replace("\u{20C96}家", "依家")
        .replace("\u{20C96}啲", "依啲")
        .replace("返屋己", "返屋企")
        .replace("屋己", "屋企")
        .replace("止不過", "只不過");
    if s.chars().any(|c| matches!(c, '\u{279A0}' | '\u{20DA7}' | '爲' | '僞' | '衆')) {
        s = s
            .chars()
            .map(|c| match c {
                '\u{279A0}' => '呃',
                '\u{20DA7}' => '掂',
                '爲' => '為',
                '僞' => '偽',
                '衆' => '眾',
                other => other,
            })
            .collect();
    }
    s
}

fn normalize_stroke_code(raw: &str) -> Option<String> {
    if raw.is_empty() || raw.len() > 32 {
        return None;
    }
    let mut out = String::with_capacity(raw.len());
    for b in raw.bytes() {
        let c = match b {
            b'w' | b'W' | b'h' | b'H' | b'1' => 'h',
            b's' | b'S' | b'2' => 's',
            b'a' | b'A' | b'p' | b'P' | b'3' => 'p',
            b'd' | b'D' | b'n' | b'N' | b'4' => 'n',
            b'z' | b'Z' | b'5' => 'z',
            _ => return None,
        };
        out.push(c);
    }
    Some(out)
}

fn hk_sort_key(ch: &str, hk_char_rank: &HashMap<String, usize>, orig_idx: usize) -> (usize, u8, usize) {
    let rank = hk_char_rank.get(ch).copied().unwrap_or(usize::MAX);
    let bmp_tier = match ch.chars().next() {
        Some(c) if (0x4E00..=0x9FFF).contains(&(c as u32)) => 0u8,
        Some(c) if (0x3400..=0x4DBF).contains(&(c as u32)) => 1u8,
        _ => 2u8,
    };
    (rank, bmp_tier, orig_idx)
}

fn is_private_use_tofu(s: &str) -> bool {
    s.chars().any(|c| {
        let u = c as u32;
        (0xE000..=0xF8FF).contains(&u) || (0xF0000..=0x10FFFF).contains(&u)
    })
}

fn is_cjk_compat_ideograph(s: &str) -> bool {
    let mut chars = s.chars();
    let Some(c) = chars.next() else {
        return false;
    };
    if chars.next().is_some() {
        return false;
    }
    let u = c as u32;
    (0xF900..=0xFAFF).contains(&u) || (0x2F800..=0x2FA1F).contains(&u)
}

fn push_bucket_dedup_nfc(bucket: &mut Vec<String>, nfc_pos: &mut HashMap<String, usize>, val: String) {
    let nfc = normalize_nfc(&val);
    if let Some(&idx) = nfc_pos.get(&nfc) {
        if is_cjk_compat_ideograph(&bucket[idx]) && !is_cjk_compat_ideograph(&val) {
            bucket[idx] = val;
        }
        return;
    }
    let idx = bucket.len();
    bucket.push(val);
    nfc_pos.insert(nfc, idx);
}

fn extract_cin_chardef_rows(content: &str, allow_hash_key: bool) -> Vec<(String, String)> {
    let mut rows: Vec<(String, String)> = Vec::new();
    let mut in_chardef = false;
    for raw_line in content.lines() {
        let line = raw_line.trim_start_matches('\u{FEFF}').trim();
        if line.is_empty() {
            continue;
        }
        if line.eq_ignore_ascii_case("%chardef begin") {
            in_chardef = true;
            continue;
        }
        if line.eq_ignore_ascii_case("%chardef end") {
            in_chardef = false;
            continue;
        }
        if !in_chardef {
            continue;
        }
        let Some(ws_pos) = line.find(|c: char| c == ' ' || c == '\t') else {
            continue;
        };
        let key = line[..ws_pos].trim().to_ascii_lowercase();
        let val = line[ws_pos..].trim();
        if key.is_empty() || val.is_empty() || contains_legacy_brand(val) {
            continue;
        }
        if key.starts_with('#') && (key.len() > 1 || !allow_hash_key || val.chars().count() != 1) {
            continue;
        }
        rows.push((key, val.to_string()));
    }
    rows
}

/// Parses and cleans MIT OpenVanilla `cj.cin` + `cj-ext.cin` (`Generic-cj-cin`, 倉頡三代 / Cangjie 3):
/// 1. Loads `cj.cin` FIRST as the curated base (`hi -> [么, 鬼]`, `oinr -> 含`, `omnr -> 何`, `rmhqo -> 跌`)
///    recording all pure `a..=z` NFC values in `base_nfc`.
/// 2. Merges `cj-ext.cin` (CNS11643/HKSCS extended codes) skipping Unicode Private Use Area tofu
///    (`U+E000..=U+F8FF`, `U+F0000..=U+10FFFF`) and skipping any `a..=z` entry whose NFC value is
///    already covered by `base_nfc` (eliminating secondary duplicates `omnr -> 含`, `rvhqo -> 跌`,
///    `ywgv -> 裏, 裏`) while preserving BMP CJK, Ext-A, punctuation (`?`, `*`, `#`, `z`-codes), and Plane-2 HKSCS (`𨋢`).
/// 3. Falls back to a compact pure-Rust MIT Cangjie 3 table when `--from-source-only` runs offline.
fn parse_and_clean_cangjie3_cin(openvanilla_dir: Option<&Path>) -> Result<CinTable, String> {
    let base_path = openvanilla_dir.map(|d| d.join("cj.cin")).filter(|p| p.is_file());
    let ext_path = openvanilla_dir.map(|d| d.join("cj-ext.cin")).filter(|p| p.is_file());

    let (Some(base_path), Some(ext_path)) = (base_path, ext_path) else {
        let mut keynames = build_cangjie_keynames();
        keynames.insert("#".to_string(), "＃".to_string());
        let mut entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
        for &(k, vals) in &[
            ("a", &["日"][..]),
            ("b", &["月"][..]),
            ("hqi", &["我"][..]),
            ("onf", &["你"][..]),
            ("ohvf", &["係"][..]),
            ("hda", &["香"][..]),
            ("etcu", &["港"][..]),
            ("hi", &["么", "鬼"][..]),
            ("oinr", &["含"][..]),
            ("omnr", &["何"][..]),
            ("rmhqo", &["跌"][..]),
            ("ywgv", &["裏"][..]),
            ("dlwv", &["樓"][..]),
            ("mwyl", &["面"][..]),
            ("rhhe", &["嚟"][..]),
            ("jjyt", &["𨋢"][..]),
            ("?", &["？"][..]),
            ("*", &["＊", "†", "‡", "§"][..]),
            ("#", &["＃"][..]),
            (",", &["，"][..]),
            (".", &["。"][..]),
        ] {
            entries.insert(k.to_string(), vals.iter().map(|s| s.to_string()).collect());
        }
        let mut table = CinTable {
            id: "Generic-cj-cin".to_string(),
            ename: "Cangjie 3".to_string(),
            cname: "倉頡三代".to_string(),
            tcname: "倉頡三代".to_string(),
            scname: "仓颉三代".to_string(),
            selkey: "123456789".to_string(),
            endkey: String::new(),
            case_sensitive: false,
            max_keystroke: None,
            auto_compose: None,
            keynames,
            entries,
            reverse: HashMap::new(),
            structural_punct_mask: 0,
        };
        rebuild_cin_reverse(&mut table);
        println!(
            "[KeyKeyDbCooker] Built pure-Rust MIT offline fallback Generic-cj-cin (codes={})",
            table.entries.len()
        );
        return Ok(table);
    };

    let base_bytes = fs::read(&base_path).map_err(|e| format!("read cj.cin failed: {e}"))?;
    let base_content = CinTable::decode_cin_bytes(&base_bytes)?;
    let ext_bytes = fs::read(&ext_path).map_err(|e| format!("read cj-ext.cin failed: {e}"))?;
    let ext_content = CinTable::decode_cin_bytes(&ext_bytes)?;

    let base_meta = CinTable::parse_str("Generic-cj-cin", &base_content)?;
    let mut table = CinTable::parse_str("Generic-cj-cin", &ext_content)?;
    for (k, v) in base_meta.keynames {
        table.keynames.entry(k).or_insert(v);
    }
    table.keynames.entry("#".to_string()).or_insert_with(|| "＃".to_string());
    table.ename = "Cangjie 3".to_string();
    table.cname = "倉頡三代".to_string();
    table.tcname = "倉頡三代".to_string();
    table.scname = "仓颉三代".to_string();

    let base_rows = extract_cin_chardef_rows(&base_content, true);
    let ext_rows = extract_cin_chardef_rows(&ext_content, true);

    let mut clean_entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut bucket_nfc_maps: HashMap<String, HashMap<String, usize>> = HashMap::new();
    let mut base_nfc: HashSet<String> = HashSet::new();
    let mut dropped_pua = 0usize;
    let mut dropped_dup_base = 0usize;

    // Pass 1: Load curated base `cj.cin` first so leading order & canonical codes win.
    for (k, v) in base_rows {
        if is_private_use_tofu(&v) {
            dropped_pua += 1;
            continue;
        }
        let is_az = !k.is_empty() && k.bytes().all(|b| b.is_ascii_lowercase());
        if is_az {
            base_nfc.insert(normalize_nfc(&v));
        }
        let bucket = clean_entries.entry(k.clone()).or_default();
        let nfc_pos = bucket_nfc_maps.entry(k).or_default();
        push_bucket_dedup_nfc(bucket, nfc_pos, v);
    }

    // Pass 2: Merge extended `cj-ext.cin`, skipping PUA tofu and duplicate `a..=z` base chars.
    for (k, v) in ext_rows {
        if is_private_use_tofu(&v) {
            dropped_pua += 1;
            continue;
        }
        let is_az = !k.is_empty() && k.bytes().all(|b| b.is_ascii_lowercase());
        if is_az && base_nfc.contains(&normalize_nfc(&v)) {
            dropped_dup_base += 1;
            continue;
        }
        let bucket = clean_entries.entry(k.clone()).or_default();
        let nfc_pos = bucket_nfc_maps.entry(k).or_default();
        push_bucket_dedup_nfc(bucket, nfc_pos, v);
    }

    // Guarantee `# -> ＃` is present even if upstream commented `#` lines differently.
    {
        let bucket = clean_entries.entry("#".to_string()).or_default();
        let nfc_pos = bucket_nfc_maps.entry("#".to_string()).or_default();
        if bucket.is_empty() {
            push_bucket_dedup_nfc(bucket, nfc_pos, "＃".to_string());
        }
    }

    table.entries = clean_entries;
    table.rebuild_structural_punct_mask();
    rebuild_cin_reverse(&mut table);
    println!(
        "[KeyKeyDbCooker] Cleaned Generic-cj-cin (MIT OpenVanilla cj.cin + cj-ext.cin): base_chars={}, dropped_pua={}, dropped_dup_base={}, codes={}",
        base_nfc.len(),
        dropped_pua,
        dropped_dup_base,
        table.entries.len()
    );
    Ok(table)
}

/// Cleans MIT OpenVanilla `simplex-ext.cin` (`Generic-simplex-cin`, 速成三代 / Quick 3) and backfills
/// missing single-char pure-alpha non-`z` entries (including ~1,000 HKSCS / Plane-2 HK characters) from
/// cleaned `Generic-cj-cin` by `first + last` radical strictly AFTER existing `simplex-ext.cin` buckets
/// so classic Quick 3 candidate order (`hi #1 == 凡`, `dv == 樓`, `ml == 面`) never shifts.
fn parse_and_clean_quick3_cin(
    openvanilla_dir: Option<&Path>,
    cj3_table: &CinTable,
) -> Result<CinTable, String> {
    let Some(path) = openvanilla_dir
        .map(|d| d.join("simplex-ext.cin"))
        .filter(|p| p.is_file())
    else {
        let mut entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
        for &(k, vals) in &[
            ("a", &["日"][..]),
            ("aa", &["昌", "晶"][..]),
            ("hi", &["凡", "鬼"][..]),
            ("of", &["伙", "你", "係"][..]),
            ("ha", &["香"][..]),
            ("eu", &["港"][..]),
            ("dv", &["樓"][..]),
            ("ml", &["面"][..]),
            ("re", &["嚟"][..]),
            ("jt", &["𨋢"][..]),
            ("zb", &["，", "╴", "︿"][..]),
            ("zc", &["、", "︴", "﹀", "①", "②"][..]),
            ("zd", &["。", "﹏", "「"][..]),
            ("zx", &["︱", "︾", "‵"][..]),
        ] {
            entries.insert(k.to_string(), vals.iter().map(|s| s.to_string()).collect());
        }
        let mut table = CinTable {
            id: "Generic-simplex-cin".to_string(),
            ename: "Quick 3".to_string(),
            cname: "速成三代".to_string(),
            tcname: "速成三代".to_string(),
            scname: "速成三代".to_string(),
            selkey: "123456789".to_string(),
            endkey: String::new(),
            case_sensitive: false,
            max_keystroke: None,
            auto_compose: None,
            keynames: build_cangjie_keynames(),
            entries,
            reverse: HashMap::new(),
            structural_punct_mask: 0,
        };
        rebuild_cin_reverse(&mut table);
        println!(
            "[KeyKeyDbCooker] Built pure-Rust MIT offline fallback Generic-simplex-cin (codes={})",
            table.entries.len()
        );
        return Ok(table);
    };

    let mut table = CinTable::parse_file("Generic-simplex-cin", &path)?;
    table.ename = "Quick 3".to_string();
    table.cname = "速成三代".to_string();
    table.tcname = "速成三代".to_string();
    table.scname = "速成三代".to_string();

    let mut dropped_pua = 0usize;
    let mut backfilled_from_cj3 = 0usize;
    let mut clean_entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut bucket_nfc_maps: HashMap<String, HashMap<String, usize>> = HashMap::new();
    let mut existing_nfc: HashSet<String> = HashSet::new();

    // Pass 1: Clean OpenVanilla `simplex-ext.cin` verbatim while recording covered NFC values.
    for (k, vals) in std::mem::take(&mut table.entries) {
        let is_alpha_non_z = !k.is_empty()
            && k.bytes().all(|b| b.is_ascii_lowercase())
            && !k.starts_with('z');
        let mut bucket = Vec::new();
        let mut nfc_pos: HashMap<String, usize> = HashMap::new();
        for v in vals {
            if is_private_use_tofu(&v) || contains_legacy_brand(&v) {
                dropped_pua += 1;
                continue;
            }
            if is_alpha_non_z {
                existing_nfc.insert(normalize_nfc(&v));
            }
            push_bucket_dedup_nfc(&mut bucket, &mut nfc_pos, v);
        }
        if !bucket.is_empty() {
            bucket_nfc_maps.insert(k.clone(), nfc_pos);
            clean_entries.insert(k, bucket);
        }
    }

    // Pass 2: Append missing single-char pure-alpha non-`z` entries from cleaned `Generic-cj-cin`
    // by first+last radical so Quick 3 reaches 1:1 HKSCS parity without shifting existing slots.
    for (cj_key, vals) in &cj3_table.entries {
        if cj_key.is_empty()
            || cj_key.starts_with('z')
            || !cj_key.bytes().all(|b| b.is_ascii_lowercase())
        {
            continue;
        }
        let kb = cj_key.as_bytes();
        let qk = if kb.len() == 1 {
            cj_key.clone()
        } else {
            let mut s = String::with_capacity(2);
            s.push(kb[0] as char);
            s.push(kb[kb.len() - 1] as char);
            s
        };
        for v in vals {
            if v.chars().count() != 1 || is_private_use_tofu(v) || contains_legacy_brand(v) {
                continue;
            }
            let nfc = normalize_nfc(v);
            if existing_nfc.contains(&nfc) {
                continue;
            }
            let bucket = clean_entries.entry(qk.clone()).or_default();
            let nfc_pos = bucket_nfc_maps.entry(qk.clone()).or_default();
            let before_len = bucket.len();
            push_bucket_dedup_nfc(bucket, nfc_pos, v.clone());
            if bucket.len() > before_len {
                backfilled_from_cj3 += 1;
            }
        }
    }

    table.entries = clean_entries;
    table.rebuild_structural_punct_mask();
    rebuild_cin_reverse(&mut table);
    println!(
        "[KeyKeyDbCooker] Cleaned Generic-simplex-cin (MIT OpenVanilla Quick 3 + CJ3 HKSCS backfill): dropped_pua={}, backfilled_from_cj3={}, codes={}",
        dropped_pua,
        backfilled_from_cj3,
        table.entries.len()
    );
    Ok(table)
}

/// Bundled Keith Li personal Yale-derived Cantonese table (`鬆馳耶魯 / RelaxHK`, MIT License).
/// Modified from Cantonese Yale and maintained by Keith Li with relaxed spelling tolerance
/// accepting common Cantonese lazy-sound (`懶音`) variants. Preserves exact `%chardef` candidate order.
const RELAXHK_CIN_RAW: &str = include_str!("../../../DataTables/Relaxhk.cin");

fn build_relaxhk_cin() -> Result<CinTable, String> {
    let mut table = CinTable::parse_str("Generic-Relaxhk-cin", RELAXHK_CIN_RAW)?;
    table.ename = "RelaxHK".to_string();
    table.cname = "鬆馳耶魯".to_string();
    table.tcname = "鬆馳耶魯".to_string();
    table.scname = "松驰耶鲁".to_string();
    rebuild_cin_reverse(&mut table);
    let pair_count: usize = table.entries.values().map(|v| v.len()).sum();
    println!(
        "[KeyKeyDbCooker] Bundled Keith Li Generic-Relaxhk-cin (鬆馳耶魯): codes={}, pairs={}",
        table.entries.len(),
        pair_count
    );
    Ok(table)
}

/// Bundled multi-habit Hong Kong Cantonese table (`新耶魯 / NewYale`, MIT compilation; CC-BY-4.0 Adapted Material).
const NEWYALE_CIN_RAW: &str = include_str!("../../../DataTables/NewYale.cin");

fn build_newyale_cin() -> Result<CinTable, String> {
    let mut table = CinTable::parse_str("Generic-NewYale-cin", NEWYALE_CIN_RAW)?;
    table.ename = "NewYale".to_string();
    table.cname = "新耶魯".to_string();
    table.tcname = "新耶魯".to_string();
    table.scname = "新耶鲁".to_string();
    rebuild_cin_reverse(&mut table);
    let pair_count: usize = table.entries.values().map(|v| v.len()).sum();
    println!(
        "[KeyKeyDbCooker] Bundled Generic-NewYale-cin (新耶魯): codes={}, pairs={}",
        table.entries.len(),
        pair_count
    );
    Ok(table)
}

/// Pure-Rust MIT auxiliary table: 32 ASCII punctuation identity pairs (`Punctuations-cj-halfwidth-cin`).
fn build_halfwidth_punctuations_cin() -> CinTable {
    const ASCII_PUNCTS: &[&str] = &[
        "!", "\"", "#", "$", "%", "&", "'", "(", ")", "*", "+", ",", "-", ".", "/",
        ":", ";", "<", "=", ">", "?", "@", "[", "\\", "]", "^", "_", "`", "{", "|", "}", "~",
    ];
    let mut keynames = BTreeMap::new();
    let mut entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    for &p in ASCII_PUNCTS {
        keynames.insert(p.to_string(), p.to_string());
        entries.insert(p.to_string(), vec![p.to_string()]);
    }
    let mut table = CinTable {
        id: "Punctuations-cj-halfwidth-cin".to_string(),
        ename: "Punctuations-cj-halfwidth".to_string(),
        cname: "半形標點".to_string(),
        tcname: "半形標點".to_string(),
        scname: "半角标点".to_string(),
        selkey: "123456789".to_string(),
        endkey: String::new(),
        case_sensitive: false,
        max_keystroke: None,
        auto_compose: None,
        keynames,
        entries,
        reverse: HashMap::new(),
        structural_punct_mask: 0,
    };
    rebuild_cin_reverse(&mut table);
    table
}

/// Pure-Rust MIT auxiliary table: 32 ASCII punctuation pairs with full-width `, -> ，` and `. -> 。`
/// (`Punctuations-cj-mixedwidth-cin`).
fn build_mixedwidth_punctuations_cin() -> CinTable {
    let mut table = build_halfwidth_punctuations_cin();
    table.id = "Punctuations-cj-mixedwidth-cin".to_string();
    table.ename = "Punctuations-cj-mixedwidth".to_string();
    table.cname = "混合標點".to_string();
    table.tcname = "混合標點".to_string();
    table.scname = "混合标点".to_string();
    table.entries.insert(",".to_string(), vec!["，".to_string()]);
    table.entries.insert(".".to_string(), vec!["。".to_string()]);
    rebuild_cin_reverse(&mut table);
    table
}

/// Pure-Rust MIT auxiliary table: Zhuyinwen standalone Bopomofo shorthand correction
/// (`BopomofoCorrection-bopomofo-correction-cin`).
fn build_bopomofo_correction_cin() -> CinTable {
    const RULES: &[(&str, &[&str])] = &[
        ("ㄅ", &["不", "吧", "比", "把", "被"]),
        ("ㄆ", &["怕", "跑", "排", "配", "破"]),
        ("ㄇ", &["嗎", "麼", "沒", "每", "媽"]),
        ("ㄈ", &["發", "放", "分", "方", "飯"]),
        ("ㄉ", &["的", "地", "得", "到", "對"]),
        ("ㄊ", &["他", "她", "它", "太", "聽"]),
        ("ㄋ", &["呢", "你", "那", "哪", "能"]),
        ("ㄌ", &["了", "啦", "來", "裡", "累"]),
        ("ㄍ", &["個", "給", "跟", "過", "哥"]),
        ("ㄎ", &["可", "看", "快", "開", "靠"]),
        ("ㄏ", &["呵", "哈", "好", "很", "還"]),
        ("ㄐ", &["就", "家", "見", "叫", "幾"]),
        ("ㄑ", &["去", "起", "請", "前", "氣"]),
        ("ㄒ", &["想", "下", "小", "先", "寫"]),
        ("ㄓ", &["這", "知", "只", "真", "中"]),
        ("ㄔ", &["吃", "出", "常", "長", "超"]),
        ("ㄕ", &["是", "說", "什", "時", "上"]),
        ("ㄖ", &["人", "讓", "日", "熱", "然"]),
        ("ㄗ", &["在", "再", "做", "自", "早"]),
        ("ㄘ", &["才", "從", "次", "錯", "猜"]),
        ("ㄙ", &["所", "死", "三", "四", "算"]),
        ("ㄧ", &["一", "以", "已", "也", "要"]),
        ("ㄨ", &["我", "無", "為", "問", "完"]),
        ("ㄩ", &["有", "又", "與", "用", "遠"]),
        ("ㄚ", &["啊", "呀", "阿", "吖"]),
        ("ㄛ", &["喔", "哦", "噢"]),
        ("ㄜ", &["呃", "額", "惡"]),
        ("ㄝ", &["耶", "欸", "也"]),
        ("ㄞ", &["哎", "唉", "愛"]),
        ("ㄟ", &["欸", "誒", "哎"]),
        ("ㄠ", &["熬", "奧", "凹"]),
        ("ㄡ", &["喔", "歐", "偶"]),
        ("ㄢ", &["安", "暗", "按"]),
        ("ㄣ", &["嗯", "恩"]),
        ("ㄤ", &["昂", "骯"]),
        ("ㄥ", &["嗯", "哼"]),
        ("ㄦ", &["而", "兒", "二"]),
    ];
    let mut keynames = BTreeMap::new();
    let mut entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    for &(k, vals) in RULES {
        keynames.insert(k.to_string(), k.to_string());
        entries.insert(k.to_string(), vals.iter().map(|s| s.to_string()).collect());
    }
    let mut table = CinTable {
        id: "BopomofoCorrection-bopomofo-correction-cin".to_string(),
        ename: "BopomofoCorrection".to_string(),
        cname: "注音文校正".to_string(),
        tcname: "注音文校正".to_string(),
        scname: "注音文校正".to_string(),
        selkey: "123456789".to_string(),
        endkey: String::new(),
        case_sensitive: false,
        max_keystroke: None,
        auto_compose: None,
        keynames,
        entries,
        reverse: HashMap::new(),
        structural_punct_mask: 0,
    };
    rebuild_cin_reverse(&mut table);
    table
}

fn xml_escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for ch in s.chars() {
        match ch {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            '\'' => out.push_str("&apos;"),
            other => out.push(other),
        }
    }
    out
}

/// Synthesizes 17 deduplicated trilingual standard Unicode Symbol Picker categories in pure MIT
/// Apple XML `<plist>` format (yielding 17 built-in + 1 User Defined = 18 categories at runtime,
/// starting with `常用符號` / `常用符号` / `Common` and ending with list-mode `顏文字` / `Emoticons`).
fn build_mit_canned_messages_xml() -> String {
    struct BuiltinSymCat {
        zh_hk: &'static str,
        zh_cn: &'static str,
        en: &'static str,
        is_button_list: bool,
        items: &'static [&'static str],
    }

    const CATS: &[BuiltinSymCat] = &[
        BuiltinSymCat {
            zh_hk: "常用符號",
            zh_cn: "常用符号",
            en: "Common",
            is_button_list: true,
            items: &[
                "，", "。", "、", "；", "：", "？", "！", "「", "」", "『",
                "』", "（", "）", "【", "】", "《", "》", "〈", "〉", "—",
                "…", "～", "·", "‧", "‘", "’", "“", "”", "※", "★",
                "☆", "○", "●", "◎", "◇", "◆", "□", "■", "△", "▲",
            ],
        },
        BuiltinSymCat {
            zh_hk: "標點符號",
            zh_cn: "标点符号",
            en: "Punctuation",
            is_button_list: true,
            items: &[
                "，", "、", "。", "．", "‧", "；", "：", "？", "！", "︰",
                "…", "‥", "﹐", "﹑", "﹒", "·", "﹔", "﹕", "﹖", "﹗",
                "｜", "–", "︱", "—", "︳", "╴", "︴", "﹏", "～", "＠",
                "＃", "＄", "％", "＆", "＊", "／", "＼", "＿", "＾", "｀",
            ],
        },
        BuiltinSymCat {
            zh_hk: "括號引號",
            zh_cn: "括号引号",
            en: "Brackets & Quotes",
            is_button_list: true,
            items: &[
                "（", "）", "〔", "〕", "｛", "｝", "〈", "〉", "《", "》",
                "「", "」", "『", "』", "【", "】", "〖", "〗", "〝", "〞",
                "‘", "’", "“", "”", "‹", "›", "«", "»", "［", "］",
                "︵", "︶", "︷", "︸", "︹", "︺", "︻", "︼", "︽", "︾",
            ],
        },
        BuiltinSymCat {
            zh_hk: "箭頭方向",
            zh_cn: "箭头方向",
            en: "Arrows",
            is_button_list: true,
            items: &[
                "←", "↑", "→", "↓", "↔", "↕", "↖", "↗", "↘", "↙",
                "⇐", "⇑", "⇒", "⇓", "⇔", "⇕", "➔", "➜", "➝", "➞",
                "➡", "⬅", "⬆", "⬇", "↩", "↪", "↺", "↻", "⇄", "⇅",
                "⇆", "⇧", "⇩", "⇦", "⇨", "▶", "◀", "▲", "▼", "▸",
            ],
        },
        BuiltinSymCat {
            zh_hk: "數學符號",
            zh_cn: "数学符号",
            en: "Mathematics",
            is_button_list: true,
            items: &[
                "＋", "－", "×", "÷", "±", "＝", "≠", "≒", "≈", "≡",
                "＜", "＞", "≦", "≧", "≤", "≥", "∞", "∝", "√", "∛",
                "∫", "∬", "∮", "∑", "∏", "∂", "∇", "∴", "∵", "∠",
                "⊥", "∥", "△", "⊙", "∩", "∪", "∈", "∉", "⊂", "⊃",
            ],
        },
        BuiltinSymCat {
            zh_hk: "單位貨幣",
            zh_cn: "单位货币",
            en: "Units & Currency",
            is_button_list: true,
            items: &[
                "HK$", "US$", "＄", "¢", "£", "¥", "€", "₩", "₹", "₽",
                "฿", "₿", "％", "‰", "‱", "℃", "℉", "°", "′", "″",
                "㎜", "㎝", "㎞", "㎡", "㎥", "㎎", "㎏", "㎖", "㎗", "ℓ",
                "㎐", "㎑", "㎒", "㎓", "㎅", "㎆", "㎇", "№", "™", "©",
            ],
        },
        BuiltinSymCat {
            zh_hk: "序號數字",
            zh_cn: "序号数字",
            en: "Circled Numbers",
            is_button_list: true,
            items: &[
                "①", "②", "③", "④", "⑤", "⑥", "⑦", "⑧", "⑨", "⑩",
                "⑪", "⑫", "⑬", "⑭", "⑮", "⑯", "⑰", "⑱", "⑲", "⑳",
                "⑴", "⑵", "⑶", "⑷", "⑸", "⑹", "⑺", "⑻", "⑼", "⑽",
                "⒈", "⒉", "⒊", "⒋", "⒌", "⒍", "⒎", "⒏", "⒐", "⒑",
            ],
        },
        BuiltinSymCat {
            zh_hk: "羅馬漢字數字",
            zh_cn: "罗马汉字数字",
            en: "Roman & CJK Numerals",
            is_button_list: true,
            items: &[
                "Ⅰ", "Ⅱ", "Ⅲ", "Ⅳ", "Ⅴ", "Ⅵ", "Ⅶ", "Ⅷ", "Ⅸ", "Ⅹ",
                "Ⅺ", "Ⅻ", "ⅰ", "ⅱ", "ⅲ", "ⅳ", "ⅴ", "ⅵ", "ⅶ", "ⅷ",
                "ⅸ", "ⅹ", "㈠", "㈡", "㈢", "㈣", "㈤", "㈥", "㈦", "㈧",
                "㈨", "㈩", "壹", "貳", "參", "肆", "伍", "陸", "柒", "捌",
            ],
        },
        BuiltinSymCat {
            zh_hk: "幾何圖形",
            zh_cn: "几何图形",
            en: "Geometric Shapes",
            is_button_list: true,
            items: &[
                "○", "●", "◎", "◇", "◆", "□", "■", "△", "▲", "▽",
                "▼", "◁", "◀", "▷", "▶", "☆", "★", "◊", "◌", "◍",
                "◐", "◑", "◒", "◓", "◢", "◣", "◤", "◥", "▪", "▫",
                "▬", "▭", "▮", "▯", "⬟", "⬠", "⬡", "⬢", "◯", "◉",
            ],
        },
        BuiltinSymCat {
            zh_hk: "框線表格",
            zh_cn: "框线表格",
            en: "Box Drawing",
            is_button_list: true,
            items: &[
                "─", "│", "┌", "┐", "└", "┘", "├", "┤", "┬", "┴",
                "┼", "━", "┃", "┏", "┓", "┗", "┛", "┣", "┫", "┳",
                "┻", "╋", "═", "║", "╔", "╗", "╚", "╝", "╠", "╣",
                "╦", "╩", "╬", "╭", "╮", "╯", "╰", "╱", "╲", "╳",
            ],
        },
        BuiltinSymCat {
            zh_hk: "希臘字母",
            zh_cn: "希腊字母",
            en: "Greek Letters",
            is_button_list: true,
            items: &[
                "Α", "Β", "Γ", "Δ", "Ε", "Ζ", "Η", "Θ", "Ι", "Κ",
                "Λ", "Μ", "Ν", "Ξ", "Ο", "Π", "Ρ", "Σ", "Τ", "Υ",
                "Φ", "Χ", "Ψ", "Ω", "α", "β", "γ", "δ", "ε", "ζ",
                "η", "θ", "ι", "κ", "λ", "μ", "ν", "ξ", "ο", "π",
                "ρ", "σ", "τ", "υ", "φ", "χ", "ψ", "ω",
            ],
        },
        BuiltinSymCat {
            zh_hk: "平假名",
            zh_cn: "平假名",
            en: "Hiragana",
            is_button_list: true,
            items: &[
                "ぁ", "あ", "ぃ", "い", "ぅ", "う", "ぇ", "え", "ぉ", "お",
                "か", "が", "き", "ぎ", "く", "ぐ", "け", "げ", "こ", "ご",
                "さ", "ざ", "し", "じ", "す", "ず", "せ", "ぜ", "そ", "ぞ",
                "た", "だ", "ち", "ぢ", "っ", "つ", "づ", "て", "で", "と", "ど",
                "な", "に", "ぬ", "ね", "の",
                "は", "ば", "ぱ", "ひ", "び", "ぴ", "ふ", "ぶ", "ぷ", "へ", "べ", "ぺ", "ほ", "ぼ", "ぽ",
                "ま", "み", "む", "め", "も",
                "ゃ", "や", "ゅ", "ゆ", "ょ", "よ",
                "ら", "り", "る", "れ", "ろ",
                "ゎ", "わ", "ゐ", "ゑ", "を", "ん",
                "゛", "゜", "ゝ", "ゞ",
            ],
        },
        BuiltinSymCat {
            zh_hk: "片假名",
            zh_cn: "片假名",
            en: "Katakana",
            is_button_list: true,
            items: &[
                "ァ", "ア", "ィ", "イ", "ゥ", "ウ", "ェ", "エ", "ォ", "オ",
                "カ", "ガ", "キ", "ギ", "ク", "グ", "ケ", "ゲ", "コ", "ゴ",
                "サ", "ザ", "シ", "ジ", "ス", "ズ", "セ", "ゼ", "ソ", "ゾ",
                "タ", "ダ", "チ", "ヂ", "ッ", "ツ", "ヅ", "テ", "デ", "ト", "ド",
                "ナ", "ニ", "ヌ", "ネ", "ノ",
                "ハ", "バ", "パ", "ヒ", "ビ", "ピ", "フ", "ブ", "プ", "ヘ", "ベ", "ペ", "ホ", "ボ", "ポ",
                "マ", "ミ", "ム", "メ", "モ",
                "ャ", "ヤ", "ュ", "ユ", "ョ", "ヨ",
                "ラ", "リ", "ル", "レ", "ロ",
                "ヮ", "ワ", "ヰ", "ヱ", "ヲ", "ン", "ヴ", "ヵ", "ヶ",
                "ー", "ヽ", "ヾ",
            ],
        },
        BuiltinSymCat {
            zh_hk: "注音符號",
            zh_cn: "注音符号",
            en: "Bopomofo",
            is_button_list: true,
            items: &[
                "ㄅ", "ㄆ", "ㄇ", "ㄈ", "ㄉ", "ㄊ", "ㄋ", "ㄌ", "ㄍ", "ㄎ",
                "ㄏ", "ㄐ", "ㄑ", "ㄒ", "ㄓ", "ㄔ", "ㄕ", "ㄖ", "ㄗ", "ㄘ",
                "ㄙ", "ㄧ", "ㄨ", "ㄩ", "ㄚ", "ㄛ", "ㄜ", "ㄝ", "ㄞ", "ㄟ",
                "ㄠ", "ㄡ", "ㄢ", "ㄣ", "ㄤ", "ㄥ", "ㄦ", "ˊ", "ˇ", "ˋ",
                "˙",
            ],
        },
        BuiltinSymCat {
            zh_hk: "特殊記號",
            zh_cn: "特殊记号",
            en: "Special & Weather",
            is_button_list: true,
            items: &[
                "✓", "✔", "✕", "✖", "✗", "✘", "®", "©", "™", "§",
                "¶", "†", "‡", "•", "‣", "◦", "♠", "♥", "♦", "♣",
                "♤", "♡", "♢", "♧", "♩", "♪", "♫", "♬", "♭", "♯",
                "☀", "☁", "☂", "☃", "☄", "☎", "☏", "☑", "☒", "☕",
            ],
        },
        BuiltinSymCat {
            zh_hk: "全形英數",
            zh_cn: "全角英数",
            en: "Fullwidth Alphanumeric",
            is_button_list: true,
            items: &[
                "Ａ", "Ｂ", "Ｃ", "Ｄ", "Ｅ", "Ｆ", "Ｇ", "Ｈ", "Ｉ", "Ｊ",
                "Ｋ", "Ｌ", "Ｍ", "Ｎ", "Ｏ", "Ｐ", "Ｑ", "Ｒ", "Ｓ", "Ｔ",
                "Ｕ", "Ｖ", "Ｗ", "Ｘ", "Ｙ", "Ｚ", "０", "１", "２", "３",
                "４", "５", "６", "７", "８", "９",
            ],
        },
        BuiltinSymCat {
            zh_hk: "顏文字",
            zh_cn: "颜文字",
            en: "Emoticons",
            is_button_list: false,
            items: &[
                "😀", "😁", "😂", "🤣", "😊", "😇", "🙂", "😉", "😍", "🥰",
                "😘", "😋", "😜", "🤪", "🤔", "🤨", "😐", "😑", "🙄", "😏",
                "😌", "😴", "😮", "😲", "😳", "🥺", "😢", "😭", "😤", "😠",
                "😎", "🤓", "🥳", "🤩", "👍", "👎", "👏", "🙌", "🙏", "🤝",
                "❤️", "💛", "💚", "💙", "💜", "🔥", "✨", "🎉", "💯", "☕",
                "🍜", "🧋", "🥟", "🇭🇰", "(^_^)", "(^-^)", "(^o^)", "(^_~)", "(>_<)", "(T_T)",
                "(;_;)", "(-_-;)", "(・∀・)", "(´・ω・｀)", "( ´ ▽ ` )ﾉ", "\\(^o^)/", "o(^▽^)o", "m(_ _)m", "orz", "(づ｡◕‿‿◕｡)づ",
                "(ノ°ο°)ノ", "ヽ(✿ﾟ▽ﾟ)ノ", "(╯°□°）╯︵ ┻━┻", "¯\\_(ツ)_/¯",
            ],
        },
    ];

    assert_eq!(CATS.len(), 17);
    assert_eq!(CATS[10].items.len(), 48);
    assert_eq!(CATS[11].items.len(), 87);
    assert_eq!(CATS[11].items.last(), Some(&"ゞ"));
    assert_eq!(CATS[16].items.len(), 74);

    let mut xml = String::with_capacity(24_000);
    xml.push_str("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    xml.push_str("<plist version=\"1.0\">\n<dict>\n  <key>CannedMessages</key>\n  <array>\n");
    for cat in CATS {
        xml.push_str("    <dict>\n      <key>Name</key>\n      <dict>\n");
        xml.push_str(&format!("        <key>zh_HK</key><string>{}</string>\n", xml_escape(cat.zh_hk)));
        xml.push_str(&format!("        <key>zh_TW</key><string>{}</string>\n", xml_escape(cat.zh_hk)));
        xml.push_str(&format!("        <key>zh_CN</key><string>{}</string>\n", xml_escape(cat.zh_cn)));
        xml.push_str(&format!("        <key>en</key><string>{}</string>\n", xml_escape(cat.en)));
        xml.push_str("      </dict>\n");
        if cat.is_button_list {
            xml.push_str("      <key>IsSymbolButtonList</key><string>true</string>\n");
            xml.push_str("      <key>Buttons</key>\n      <array>\n");
        } else {
            xml.push_str("      <key>IsSymbolButtonList</key><string>false</string>\n");
            xml.push_str("      <key>Messages</key>\n      <array>\n");
        }
        for &item in cat.items {
            xml.push_str(&format!("        <string>{}</string>\n", xml_escape(item)));
        }
        xml.push_str("      </array>\n    </dict>\n");
    }
    xml.push_str("  </array>\n</dict>\n</plist>\n");
    xml
}

fn rebuild_cin_reverse(cin: &mut CinTable) {
    cin.reverse.clear();
    for (k, vals) in &cin.entries {
        for v in vals {
            let rev = cin.reverse.entry(v.clone()).or_default();
            if !rev.contains(k) {
                rev.push(k.clone());
            }
        }
    }
}

/// Cooks license-cleared Cantonese linguistic data (`@C:`, `@CT:`, `@CR:`, `@CP:` unigrams +
/// Cantonese compound bigrams) and the 3 Hong Kong built-in `.cin` tables (`Generic-cj5-hk-cin`,
/// `Generic-simplex5-hk-cin`, `Generic-stroke5-cin`). Runs strictly AFTER Mandarin Passes 1–4b
/// so existing Mandarin Golden TC behavior remains 100% invariant.
fn cook_cantonese_and_hk_tables(
    cantonese_dir: Option<&Path>,
    cj3_fallback: &CinTable,
    quick3_table: &CinTable,
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) -> Result<(Vec<(CinTable, bool)>, HashMap<String, u32>), String> {
    let mut hk_char_rank: HashMap<String, usize> = HashMap::with_capacity(24_000);
    let mut rev_readings: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut phrase_tones: BTreeMap<String, BTreeMap<String, BTreeSet<String>>> = BTreeMap::new();
    let mut extra_spoken_phrase_tones: Vec<(String, String, Vec<Option<u8>>)> = Vec::new();
    let mut spoken_word_hits: HashMap<String, u32> = HashMap::with_capacity(32_000);
    let mut canto_derived_bigrams: Vec<(f32, String, String, String, String, f32)> = Vec::new();

    fn push_rev(rev_readings: &mut BTreeMap<String, Vec<String>>, ch: &str, toned: &str) {
        let list = rev_readings.entry(ch.to_string()).or_default();
        if list.len() < 8 && !list.iter().any(|x| x == toned) {
            list.push(toned.to_string());
        }
    }
    fn record_phrase_tones(
        phrase_tones: &mut BTreeMap<String, BTreeMap<String, BTreeSet<String>>>,
        bk: &str,
        word: &str,
        tones: &[Option<u8>],
    ) {
        if word.chars().any(|c| c.is_ascii_whitespace() || c == ':' || c == '/') {
            return;
        }
        let mut ts = String::with_capacity(tones.len());
        for t in tones {
            match t {
                Some(d) if (1..=6).contains(d) => ts.push((b'0' + *d) as char),
                _ => return,
            }
        }
        phrase_tones
            .entry(bk.to_string())
            .or_default()
            .entry(word.to_string())
            .or_default()
            .insert(ts);
    }

    let mut canto_chars_added = 0usize;
    let mut canto_phrases_added = 0usize;

    // 1. YuetYam jyutping.txt (CC0-1.0, pre-sorted in empirical HK Cantonese frequency order)
    if let Some(dir) = cantonese_dir {
        let yy_path = dir.join("yuetyam_jyutping.txt");
        if yy_path.is_file() {
            let text =
                fs::read_to_string(&yy_path).map_err(|e| format!("read yuetyam_jyutping.txt: {e}"))?;
            let mut single_rank = 0usize;
            let mut phrase_rank = 0usize;

            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let (raw_word, syl_tokens): (&str, Vec<&str>) = if let Some((w, rest)) = line.split_once('\t') {
                    (w.trim(), rest.split_whitespace().collect())
                } else {
                    let parts: Vec<&str> = line.split_whitespace().collect();
                    if parts.len() < 2 {
                        continue;
                    }
                    (parts[0], parts[1..].to_vec())
                };
                if raw_word.is_empty()
                    || syl_tokens.is_empty()
                    || contains_legacy_brand(raw_word)
                    || is_private_use_tofu(raw_word)
                {
                    continue;
                }
                let normalized_word = normalize_nfc(&normalize_hk_yuetyam_word(raw_word));
                let word = normalized_word.as_str();
                if word.is_empty() || is_private_use_tofu(word) {
                    continue;
                }
                let chars: Vec<char> = word.chars().collect();
                if chars.len() > 6 || syl_tokens.len() != chars.len() {
                    continue;
                }
                let mut bases: Vec<String> = Vec::with_capacity(chars.len());
                let mut tones: Vec<Option<u8>> = Vec::with_capacity(chars.len());
                let mut valid = true;
                for tok in syl_tokens {
                    if let Some((b, t)) = split_jyutping_syllable(tok) {
                        bases.push(b);
                        tones.push(t);
                    } else {
                        valid = false;
                        break;
                    }
                }
                if !valid {
                    continue;
                }

                if chars.len() == 1 {
                    let r = single_rank;
                    single_rank += 1;
                    hk_char_rank.entry(word.to_string()).or_insert(r);
                    let mut score =
                        (-2.10 - 1.25 * ((r as f64) + 1.0).log10()).clamp(-8.8, -2.10) as f32;
                    if let Some(c) = chars.first().copied() {
                        let u = c as u32;
                        let is_rare_plane = (0x3400..=0x4DBF).contains(&u) || u > 0xFFFF;
                        if is_rare_plane && !is_common_hk_hkscs_char(c) {
                            score = (score - 2.2).clamp(-9.5, -8.2);
                        }
                    }
                    let q = format!("{CANTONESE_KEY_PREFIX}{}", bases[0]);
                    insert_unigram_max(unigrams, &q, word, score, -0.30);
                    if let Some(t) = tones[0] {
                        let tk = format!("{CANTONESE_TONED_PREFIX}{}{t}", bases[0]);
                        insert_unigram_max(unigrams, &tk, word, score, -0.30);
                        let toned = format!("{}{t}", bases[0]);
                        push_rev(&mut rev_readings, word, &toned);
                    }
                    canto_chars_added += 1;
                } else {
                    let r = phrase_rank;
                    phrase_rank += 1;
                    let len_boost = 0.25 * ((chars.len() - 2) as f64);
                    let score = (-1.60 + len_boost - 1.10 * ((r as f64) + 1.0).log10())
                        .clamp(-7.8, -1.20) as f32;
                    let bk = bases.join("-");
                    let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
                    insert_unigram_max(unigrams, &q, word, score, -0.25);
                    record_phrase_tones(&mut phrase_tones, &bk, word, &tones);
                    canto_phrases_added += 1;

                    // Extract contextual compound bigrams from top 3..=4-char Cantonese phrases.
                    if r < 35_000
                        && (chars.len() == 3 || chars.len() == 4)
                        && chars.iter().all(|&c| is_cjk_char(c))
                    {
                        let splits: &[(usize, usize)] = if chars.len() == 3 {
                            &[(2, 1), (1, 2)]
                        } else {
                            &[(2, 2)]
                        };
                        for &(l1, _) in splits {
                            let w1: String = chars[..l1].iter().collect();
                            let w2: String = chars[l1..].iter().collect();
                            let q1 = format!("{CANTONESE_KEY_PREFIX}{}", bases[..l1].join("-"));
                            let q2 = format!("{CANTONESE_KEY_PREFIX}{}", bases[l1..].join("-"));
                            let cond_prob = (score + 1.45).clamp(-3.0, -0.25);
                            canto_derived_bigrams.push((
                                score,
                                format!("{q1} {q2}"),
                                w1,
                                q2,
                                w2,
                                cond_prob,
                            ));
                        }
                    }
                }
            }
            println!(
                "[KeyKeyDbCooker] Merged YuetYam Cantonese (CC0-1.0): {canto_chars_added} char rows, {canto_phrases_added} phrase rows"
            );
        }

        // 2. Rime Cantonese chars (CC-BY-4.0, CanCLID) — high-coverage HK character readings & weights
        let rc_chars = dir.join("jyut6ping3.chars.dict.yaml");
        if rc_chars.is_file() {
            let text = fs::read_to_string(&rc_chars)
                .map_err(|e| format!("read jyut6ping3.chars.dict.yaml: {e}"))?;
            let mut in_body = false;
            let mut added = 0usize;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if !in_body {
                    if line == "..." {
                        in_body = true;
                    }
                    continue;
                }
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let cols: Vec<&str> = line.split('\t').collect();
                if cols.len() < 2 {
                    continue;
                }
                let raw_ch = cols[0].trim();
                let jp = cols[1].trim();
                if raw_ch.chars().count() != 1
                    || contains_legacy_brand(raw_ch)
                    || is_private_use_tofu(raw_ch)
                {
                    continue;
                }
                let ch_nfc = normalize_nfc(raw_ch);
                let ch = ch_nfc.as_str();
                if ch.chars().count() != 1 || is_private_use_tofu(ch) {
                    continue;
                }
                let Some((base, tone_opt)) = split_jyutping_syllable(jp) else {
                    continue;
                };
                let explicit_pct = cols
                    .get(2)
                    .and_then(|w| w.trim().trim_end_matches('%').parse::<f32>().ok());
                let is_bmp = ch
                    .chars()
                    .next()
                    .map_or(false, |c| (0x4E00..=0x9FFF).contains(&(c as u32)));
                let default_pct = if explicit_pct.is_none() && is_bmp {
                    match hk_char_rank.get(ch).copied() {
                        Some(r) if r < 3_500 => 65.0,
                        Some(_) => 40.0,
                        None => 20.0,
                    }
                } else {
                    20.0
                };
                let pct = explicit_pct.unwrap_or(default_pct).clamp(0.1, 100.0);
                // Calibrate below YuetYam top-tier so empirical HK frequency order stays primary.
                let mut gap_score = (-8.4 + 2.2 * (pct / 100.0)).clamp(-8.6, -6.1);
                // Penalize CJK Extension-A (`U+3400..U+4DBF`) and non-BMP rare glyphs unconditionally
                // (Rime `cols[2]` is intra-character reading proportion, not corpus frequency)
                // so obscure ghosts (`㠟`, `㰀`, `䃺`, `䩋`) never outrank everyday BMP HK characters.
                if let Some(c) = ch.chars().next() {
                    let u = c as u32;
                    let is_rare_plane = (0x3400..=0x4DBF).contains(&u) || u > 0xFFFF;
                    if is_rare_plane && !is_common_hk_hkscs_char(c) {
                        gap_score = (gap_score - 2.4).clamp(-9.5, -8.4);
                    }
                }
                let q = format!("{CANTONESE_KEY_PREFIX}{base}");
                insert_unigram_max(unigrams, &q, ch, gap_score, -0.30);
                if let Some(t) = tone_opt {
                    let tk = format!("{CANTONESE_TONED_PREFIX}{base}{t}");
                    insert_unigram_max(unigrams, &tk, ch, gap_score, -0.30);
                    push_rev(&mut rev_readings, ch, &format!("{base}{t}"));
                }
                added += 1;
            }
            println!("[KeyKeyDbCooker] Merged Rime Cantonese chars (CC-BY-4.0): {added} rows");
        }

        // 3. Rime Cantonese words (CC-BY-4.0, CanCLID) — rich HK colloquial lexicon (`搭𨋢`, `搞掂`, ...)
        let rc_words = dir.join("jyut6ping3.words.dict.yaml");
        if rc_words.is_file() {
            let text = fs::read_to_string(&rc_words)
                .map_err(|e| format!("read jyut6ping3.words.dict.yaml: {e}"))?;
            let mut in_body = false;
            let mut added = 0usize;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if !in_body {
                    if line == "..." {
                        in_body = true;
                    }
                    continue;
                }
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let cols: Vec<&str> = line.split('\t').collect();
                if cols.len() < 2 {
                    continue;
                }
                let raw_word = cols[0].trim();
                let syls: Vec<&str> = cols[1].split_whitespace().collect();
                if raw_word.is_empty()
                    || contains_legacy_brand(raw_word)
                    || is_private_use_tofu(raw_word)
                {
                    continue;
                }
                let word_nfc = normalize_nfc(raw_word);
                let word = word_nfc.as_str();
                if word.is_empty() || is_private_use_tofu(word) {
                    continue;
                }
                let chars: Vec<char> = word.chars().collect();
                if chars.len() < 2 || chars.len() > 6 || syls.len() != chars.len() {
                    continue;
                }
                let mut bases = Vec::with_capacity(chars.len());
                let mut tones = Vec::with_capacity(chars.len());
                let mut valid = true;
                for tok in syls {
                    if let Some((b, t)) = split_jyutping_syllable(tok) {
                        bases.push(b);
                        tones.push(t);
                    } else {
                        valid = false;
                        break;
                    }
                }
                if !valid {
                    continue;
                }
                let len_boost = 0.25 * ((chars.len() - 2) as f32);
                // Weight unweighted Rime words by constituent Hong Kong character frequency
                // so everyday HK expressions outrank rare chemical/archaic entries.
                let mut rank_sum: f64 = 0.0;
                for &c in &chars {
                    let eff_rank: f64 = if let Some(&r) = hk_char_rank.get(&c.to_string()) {
                        r as f64
                    } else if is_common_hk_hkscs_char(c) {
                        3_500.0
                    } else {
                        let u = c as u32;
                        if (0x4E00..=0x9FFF).contains(&u) {
                            12_000.0
                        } else {
                            35_000.0
                        }
                    };
                    rank_sum += eff_rank;
                }
                let avg_rank = rank_sum / (chars.len() as f64);
                let char_freq_adj =
                    (0.45 - 0.35 * ((avg_rank + 100.0).log10() - 2.0)).clamp(-1.20, 0.45) as f32;
                let gap_score = (-5.70 + len_boost + char_freq_adj).clamp(-6.9, -4.35);
                let bk = bases.join("-");
                let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
                insert_unigram_max(unigrams, &q, word, gap_score, -0.25);
                record_phrase_tones(&mut phrase_tones, &bk, word, &tones);
                added += 1;
            }
            println!("[KeyKeyDbCooker] Merged Rime Cantonese words (CC-BY-4.0): {added} rows");
        }

        // 3b. CanCLID/expressions (CC0-1.0) — curated HK colloquial nouns, classifiers & negations
        let mut expr_added = 0usize;
        let expr_list3 = dir.join("canclid_expressions_list3.txt");
        if expr_list3.is_file() {
            let text = fs::read_to_string(&expr_list3)
                .map_err(|e| format!("read canclid_expressions_list3.txt: {e}"))?;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((jp_col, raw_word)) = line.split_once('\t') else {
                    continue;
                };
                let raw_word = raw_word.trim();
                if raw_word.is_empty()
                    || contains_legacy_brand(raw_word)
                    || is_private_use_tofu(raw_word)
                {
                    continue;
                }
                let word_nfc = normalize_nfc(raw_word);
                let word = word_nfc.as_str();
                let chars: Vec<char> = word.chars().collect();
                let syls: Vec<&str> = jp_col.split_whitespace().collect();
                if chars.len() < 2
                    || chars.len() > 6
                    || syls.len() != chars.len()
                    || !chars.iter().all(|&c| is_cjk_char(c))
                {
                    continue;
                }
                let mut bases = Vec::with_capacity(chars.len());
                let mut tones = Vec::with_capacity(chars.len());
                let mut valid = true;
                for tok in syls {
                    if let Some((b, t)) = split_jyutping_syllable(tok) {
                        bases.push(b);
                        tones.push(t);
                    } else {
                        valid = false;
                        break;
                    }
                }
                if valid {
                    let bk = bases.join("-");
                    let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
                    insert_unigram_max(unigrams, &q, word, -4.35, -0.25);
                    extra_spoken_phrase_tones.push((bk, word.to_string(), tones));
                    expr_added += 1;
                }
            }
        }
        let expr_list4 = dir.join("canclid_expressions_list4.txt");
        if expr_list4.is_file() {
            let text = fs::read_to_string(&expr_list4)
                .map_err(|e| format!("read canclid_expressions_list4.txt: {e}"))?;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let cols: Vec<&str> = line.split('\t').collect();
                if cols.len() < 3 {
                    continue;
                }
                let clf = normalize_nfc(cols[0].trim());
                let noun = normalize_nfc(cols[1].trim());
                let noun_syls: Vec<&str> = cols[2].split_whitespace().collect();
                if clf.chars().count() != 1 || noun.is_empty() {
                    continue;
                }
                let Some(clf_toned) = rev_readings.get(&clf).and_then(|v| v.first()) else {
                    continue;
                };
                let Some((clf_b, clf_t)) = split_jyutping_syllable(clf_toned) else {
                    continue;
                };
                let word_nfc = normalize_nfc(&format!("{clf}{noun}"));
                let word = word_nfc.as_str();
                let chars: Vec<char> = word.chars().collect();
                if chars.len() < 2
                    || chars.len() > 6
                    || noun_syls.len() + 1 != chars.len()
                    || !chars.iter().all(|&c| is_cjk_char(c))
                    || contains_legacy_brand(word)
                    || is_private_use_tofu(word)
                {
                    continue;
                }
                let mut bases = Vec::with_capacity(chars.len());
                let mut tones = Vec::with_capacity(chars.len());
                bases.push(clf_b);
                tones.push(clf_t);
                let mut valid = true;
                for tok in noun_syls {
                    if let Some((b, t)) = split_jyutping_syllable(tok) {
                        bases.push(b);
                        tones.push(t);
                    } else {
                        valid = false;
                        break;
                    }
                }
                if valid {
                    let bk = bases.join("-");
                    let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
                    insert_unigram_max(unigrams, &q, word, -4.35, -0.25);
                    extra_spoken_phrase_tones.push((bk, word.to_string(), tones));
                    expr_added += 1;
                }
            }
        }
        let expr_neg = dir.join("canclid_expressions_negation.txt");
        if expr_neg.is_file() {
            let text = fs::read_to_string(&expr_neg)
                .map_err(|e| format!("read canclid_expressions_negation.txt: {e}"))?;
            let mut active_head: Option<(char, &str, u8)> = None;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() {
                    continue;
                }
                if let Some(tag) = line.strip_prefix('#') {
                    match tag.trim() {
                        "mou4" => active_head = Some(('無', "mou", 4)),
                        "mou5" => active_head = Some(('冇', "mou", 5)),
                        _ => {}
                    }
                    continue;
                }
                let Some((head_ch, head_base, head_tone)) = active_head else {
                    continue;
                };
                let word_nfc = normalize_nfc(line);
                let word = word_nfc.as_str();
                let chars: Vec<char> = word.chars().collect();
                if chars.len() < 2
                    || chars.len() > 6
                    || chars[0] != head_ch
                    || !chars.iter().all(|&c| is_cjk_char(c))
                    || contains_legacy_brand(word)
                    || is_private_use_tofu(word)
                {
                    continue;
                }
                let mut bases = Vec::with_capacity(chars.len());
                let mut tones = Vec::with_capacity(chars.len());
                bases.push(head_base.to_string());
                tones.push(Some(head_tone));
                let mut valid = true;
                for &ch in &chars[1..] {
                    let ch_s = ch.to_string();
                    if let Some((b, t)) = rev_readings
                        .get(&ch_s)
                        .and_then(|v| v.first())
                        .and_then(|r| split_jyutping_syllable(r))
                    {
                        bases.push(b);
                        tones.push(t);
                    } else {
                        valid = false;
                        break;
                    }
                }
                if valid {
                    let bk = bases.join("-");
                    let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
                    insert_unigram_max(unigrams, &q, word, -4.30, -0.25);
                    extra_spoken_phrase_tones.push((bk, word.to_string(), tones));
                    expr_added += 1;
                }
            }
        }

        // 3c. HKCanCor conversational spoken token counts (CC-BY-4.0, 4x human-segmented weight)
        let mut hkcancor_added = 0usize;
        let hkcancor_tsv = dir.join("hkcancor_tokens.tsv");
        if hkcancor_tsv.is_file() {
            let text = fs::read_to_string(&hkcancor_tsv)
                .map_err(|e| format!("read hkcancor_tokens.tsv: {e}"))?;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() {
                    continue;
                }
                let cols: Vec<&str> = line.split('\t').collect();
                if cols.len() < 3 {
                    continue;
                }
                let raw_word = cols[0].trim();
                let Ok(cnt) = cols[2].trim().parse::<u32>() else {
                    continue;
                };
                if cnt == 0
                    || raw_word.is_empty()
                    || contains_legacy_brand(raw_word)
                    || is_private_use_tofu(raw_word)
                {
                    continue;
                }
                let word_nfc = normalize_nfc(raw_word);
                let word = word_nfc.as_str();
                let chars: Vec<char> = word.chars().collect();
                let syls: Vec<&str> = cols[1].split_whitespace().collect();
                if chars.len() < 2
                    || chars.len() > 6
                    || syls.len() != chars.len()
                    || !chars.iter().all(|&c| is_cjk_char(c))
                {
                    continue;
                }
                let mut bases = Vec::with_capacity(chars.len());
                let mut tones = Vec::with_capacity(chars.len());
                let mut valid = true;
                for tok in syls {
                    if let Some((b, t)) = split_jyutping_syllable(tok) {
                        bases.push(b);
                        tones.push(t);
                    } else {
                        valid = false;
                        break;
                    }
                }
                if valid {
                    let bk = bases.join("-");
                    let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
                    insert_unigram_max(unigrams, &q, word, -4.60, -0.25);
                    extra_spoken_phrase_tones.push((bk, word.to_string(), tones));
                    *spoken_word_hits.entry(word.to_string()).or_insert(0) = spoken_word_hits
                        .get(word)
                        .copied()
                        .unwrap_or(0)
                        .saturating_add(cnt.saturating_mul(4));
                    hkcancor_added += 1;
                }
            }
        }

        // 3d. CTCPC spoken Hong Kong Cantonese sentences (CC0-1.0) counted via left-to-right
        //     Longest-Match (MaxMatch, len 6..=2) over known multi-char Cantonese phrases so
        //     longer spoken compounds (`香港人`, `唔好意思`) never falsely inflate boundary sub-words.
        let mut ctcpc_matches = 0usize;
        let ctcpc_path = dir.join("ctcpc_sents.txt");
        if ctcpc_path.is_file() {
            let mut known_canto_words: HashSet<String> = HashSet::with_capacity(140_000);
            for (q, bucket) in unigrams.iter() {
                let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
                    continue;
                };
                if bk.starts_with("@ny:") || !bk.contains('-') {
                    continue;
                }
                for word in bucket.keys() {
                    let clen = word.chars().count();
                    if (2..=6).contains(&clen) && word.chars().all(is_cjk_char) {
                        known_canto_words.insert(word.clone());
                    }
                }
            }
            let text = fs::read_to_string(&ctcpc_path)
                .map_err(|e| format!("read ctcpc_sents.txt: {e}"))?;
            let mut cjk_run: Vec<char> = Vec::with_capacity(64);
            let mut cand_buf = String::with_capacity(24);
            let mut flush_run = |run: &mut Vec<char>,
                                 known: &HashSet<String>,
                                 hits: &mut HashMap<String, u32>,
                                 total: &mut usize| {
                if run.len() >= 2 {
                    let mut idx = 0usize;
                    while idx < run.len() {
                        let max_l = 6usize.min(run.len() - idx);
                        let mut matched = false;
                        for len in (2..=max_l).rev() {
                            cand_buf.clear();
                            for &c in &run[idx..idx + len] {
                                cand_buf.push(c);
                            }
                            if known.contains(&cand_buf) {
                                let cur = hits.get(&cand_buf).copied().unwrap_or(0);
                                if cur == 0 {
                                    hits.insert(cand_buf.clone(), 1);
                                } else if let Some(slot) = hits.get_mut(&cand_buf) {
                                    *slot = slot.saturating_add(1);
                                }
                                *total += 1;
                                idx += len;
                                matched = true;
                                break;
                            }
                        }
                        if !matched {
                            idx += 1;
                        }
                    }
                }
                run.clear();
            };
            for ch in text.chars() {
                if is_cjk_char(ch) {
                    cjk_run.push(ch);
                } else if !cjk_run.is_empty() {
                    flush_run(&mut cjk_run, &known_canto_words, &mut spoken_word_hits, &mut ctcpc_matches);
                }
            }
            if !cjk_run.is_empty() {
                flush_run(&mut cjk_run, &known_canto_words, &mut spoken_word_hits, &mut ctcpc_matches);
            }
        }

        // 3e. Dominant-reading spoken-HK frequency promotion (`hits >= 2` noise floor;
        //     only promotes readings within 0.45 log10 of each word's best existing reading).
        let mut spoken_promoted = 0usize;
        if !spoken_word_hits.is_empty() {
            let mut max_word_prob: HashMap<String, f32> = HashMap::with_capacity(140_000);
            for (q, bucket) in unigrams.iter() {
                let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
                    continue;
                };
                if bk.starts_with("@ny:") || !bk.contains('-') {
                    continue;
                }
                for (word, &(prob, _)) in bucket {
                    max_word_prob
                        .entry(word.clone())
                        .and_modify(|m| {
                            if prob > *m {
                                *m = prob;
                            }
                        })
                        .or_insert(prob);
                }
            }
            for (q, bucket) in unigrams.iter_mut() {
                let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
                    continue;
                };
                if bk.starts_with("@ny:") || !bk.contains('-') {
                    continue;
                }
                for (word, (prob, _)) in bucket.iter_mut() {
                    let Some(&hits) = spoken_word_hits.get(word) else {
                        continue;
                    };
                    if hits < 2 {
                        continue;
                    }
                    let max_p = max_word_prob.get(word).copied().unwrap_or(*prob);
                    if *prob < max_p - 0.45 {
                        continue;
                    }
                    let char_len = word.chars().count();
                    let len_bonus = 0.12 * (char_len.saturating_sub(2) as f32);
                    // Cap `@C:` spoken promotion strictly at `-4.20` (below `-4.15 = -5.00 + 0.85`
                    // `DEFERRED_HIGH_CONF_PROMOTE_FLOOR` and below `ESSENTIAL_CANTO_PHRASES` `-1.85..-2.40`)
                    // so spoken HK phrases rise cleanly above unweighted Rime words (`-5.70`) without
                    // hijacking single-syllable Page-1 lists (`moh`/`pak`/`pan`) or `yiga -> 依家`.
                    // Full conversational ranking (`-4.45..-2.25`) is applied inside `@CI:` below.
                    let spoken_floor = (-5.20 + 0.45 * ((hits as f32) + 1.0).log10() + len_bonus)
                        .clamp(-5.15, -4.20);
                    if spoken_floor > *prob {
                        *prob = spoken_floor;
                        spoken_promoted += 1;
                    }
                }
            }
        }
        println!(
            "[KeyKeyDbCooker] Spoken-HK enrichment (CanCLID/expressions CC0-1.0={expr_added}, HKCanCor CC-BY-4.0={hkcancor_added}, CTCPC CC0-1.0 matches={ctcpc_matches}, promoted={spoken_promoted})"
        );
    }

    // 4. Essential Hong Kong Cantonese baseline (guarantees online quality floor & offline `--from-source-only` support)
    const ESSENTIAL_CANTO_CHARS: &[(&str, &str, f32)] = &[
        ("我", "ngo5", -2.15), ("係", "hai6", -2.20), ("你", "nei5", -2.22), ("佢", "keoi5", -2.25),
        ("唔", "m4", -2.28), ("嘅", "ge3", -2.30), ("有", "jau5", -2.32), ("冇", "mou5", -2.35),
        ("一", "jat1", -2.25), ("日", "jat6", -2.75), ("兩", "loeng5", -2.65), ("個", "go3", -2.40),
        ("人", "jan4", -2.45), ("為", "wai4", -2.38), ("為", "wai6", -2.42),
        ("嚟", "lai4", -2.36), ("嚟", "lei4", -3.25), ("俾", "bei2", -2.42),
        ("嗰", "go2", -2.42), ("啲", "di1", -2.38), ("咗", "zo2", -2.36), ("嘢", "je5", -2.42),
        ("喺", "hai2", -2.38), ("咁", "gam2", -2.45), ("咁", "gam3", -2.48), ("乜", "mat1", -2.55),
        ("咩", "me1", -2.58), ("呢", "nei1", -2.48), ("呢", "ni1", -2.50), ("呢", "ne1", -2.55),
        ("點", "dim2", -2.52), ("解", "gaai2", -2.68), ("真", "zan1", -2.50), ("細", "sai3", -2.68),
        ("路", "lou6", -2.70), ("屋", "uk1", -2.68), ("企", "kei2", -2.72), ("依", "ji1", -2.75),
        ("家", "gaa1", -2.65), ("呃", "ngaak1", -2.85), ("呃", "ak1", -2.90),
        ("搵", "wan2", -2.65), ("睇", "tai2", -2.55), ("揀", "gaan2", -2.80), ("咪", "mai5", -2.75),
        ("過", "gwo3", -2.55), ("做", "zou6", -2.50), ("會", "wui5", -2.48), ("要", "jiu3", -2.48),
        ("同", "tung4", -2.52), ("都", "dou1", -2.42), ("就", "zau6", -2.45), ("得", "dak1", -2.48),
        ("香", "hoeng1", -2.70), ("港", "gong2", -2.68), ("講", "gong2", -2.72),
        ("廣", "gwong2", -2.85), ("東", "dung1", -2.80), ("話", "waa2", -2.78), ("該", "goi1", -2.95),
        ("晒", "saai3", -2.80), ("搭", "daap3", -3.00), ("𨋢", "lip1", -3.20), ("搞", "gaau2", -2.95),
        ("掂", "dim6", -2.85), ("張", "zoeng1", -2.95), ("學", "hok6", -2.85), ("友", "jau5", -3.00),
        ("女", "neoi5", -2.88), ("哋", "dei6", -2.65), ("本", "bun2", -2.90), ("粵", "jyut6", -3.00),
        ("語", "jyu5", -2.95), ("多", "do1", -2.60), ("謝", "ze6", -2.95), ("對", "deoi3", -2.70),
        ("住", "zyu6", -2.85), ("問", "man6", -2.85), ("題", "tai4", -2.90), ("飲", "jam2", -2.95),
        ("茶", "caa4", -2.95), ("返", "faan1", -2.75), ("工", "gung1", -2.85), ("食", "sik6", -2.75),
        ("飯", "faan6", -2.95), ("五", "ng5", -2.95), ("爸", "baa1", -3.10), ("媽", "maa1", -3.10),
        ("馬", "maa5", -3.15), ("去", "heoi3", -2.55), ("出", "ceot1", -2.70), ("水", "seoi2", -2.80),
        ("月", "jyut6", -2.80), ("電", "din6", -2.85), ("腦", "nou5", -3.05), ("好", "hou2", -2.35),
        ("大", "daai6", -2.55), ("小", "siu2", -2.70), ("中", "zung1", -2.55), ("國", "gwok3", -2.65),
        ("九", "gau2", -2.75), ("龍", "lung4", -2.85), ("新", "san1", -2.68), ("界", "gaai3", -2.82),
        ("㗎", "gaa3", -2.75), ("喎", "wo3", -2.82), ("囉", "lo1", -2.80), ("啫", "ze1", -2.85),
        ("啩", "gwaa3", -2.95), ("邨", "cyun1", -2.95), ("埗", "bou2", -3.05),
        ("收", "sau1", -2.85), ("吹", "ceoi1", -2.95), ("埋", "maai4", -2.85), ("單", "daan1", -2.85),
        ("車", "ce1", -2.75), ("塞", "sak1", -3.05), ("打", "daa2", -2.75), ("風", "fung1", -2.85),
        ("堂", "tong4", -2.95), ("外", "ngoi6", -2.80), ("賣", "maai6", -2.85), ("巴", "baa1", -2.95),
        ("鐵", "tit3", -2.95), ("密", "mat6", -3.00), ("碼", "maa5", -3.00), ("宵", "siu1", -3.10),
        ("夜", "je6", -2.90), ("早", "zou2", -2.85), ("唞", "tau2", -3.15), ("執", "zap1", -2.95),
        ("笠", "lap1", -3.15), ("傾", "king1", -2.95), ("偈", "gai2", -3.10), ("凍", "dung3", -2.95),
        ("檸", "ning4", -3.10), ("西", "sai1", -2.80), ("士", "si2", -2.95), ("菠", "bo1", -3.15),
        ("蘿", "lo4", -3.15), ("油", "jau2", -2.95), ("紅", "hung4", -2.85), ("磡", "ham3", -3.15),
        ("佐", "zo2", -3.05), ("敦", "deon1", -3.05), ("天", "tin1", -2.75), ("圍", "wai4", -2.95),
        ("麻", "maa4", -3.05), ("地", "dei2", -2.75),
        ("尖", "zim1", -2.95), ("沙", "saa1", -2.85), ("咀", "zeoi2", -3.05), ("深", "sam1", -2.85),
        ("將", "zoeng1", -2.80), ("軍", "gwan1", -2.95), ("澳", "ou3", -2.95), ("觀", "gun1", -2.95),
        ("塘", "tong4", -3.00), ("荃", "cyun4", -3.15), ("灣", "waan1", -2.85), ("銅", "tung4", -3.05),
        ("鑼", "lo4", -3.15), ("青", "cing1", -2.90), ("衣", "ji1", -2.95), ("貢", "gung3", -3.10),
        ("薄", "bok6", -3.05), ("扶", "fu4", -3.10), ("林", "lam4", -2.95), ("慈", "ci4", -3.10),
        ("雲", "wan4", -2.95), ("山", "saan1", -2.80), ("土", "tou2", -2.95), ("瓜", "gwaa1", -3.05),
        ("角", "gok3", -2.90), ("埔", "bou3", -3.05),
    ];
    for (idx, &(ch, toned, sc)) in ESSENTIAL_CANTO_CHARS.iter().enumerate() {
        let floor_rank = idx + 120;
        hk_char_rank
            .entry(ch.to_string())
            .and_modify(|r| {
                if *r > floor_rank {
                    *r = floor_rank;
                }
            })
            .or_insert(floor_rank);
        if let Some((base, Some(t))) = split_jyutping_syllable(toned) {
            let q = format!("{CANTONESE_KEY_PREFIX}{base}");
            insert_unigram_floor(unigrams, &q, ch, sc, -0.30);
            let tk = format!("{CANTONESE_TONED_PREFIX}{base}{t}");
            insert_unigram_floor(unigrams, &tk, ch, sc, -0.30);
            push_rev(&mut rev_readings, ch, toned);
        }
    }
    // Guarantee modern standard HK forms strictly outrank archaic/Simplified variants in Cangjie5/Quick5/Stroke5.
    for &(std_ch, archaic_ch) in &[
        ("為", "爲"),
        ("吃", "喫"),
        ("個", "个"),
        ("偽", "僞"),
        ("眾", "衆"),
    ] {
        let std_r = hk_char_rank.get(std_ch).copied();
        let arch_r = hk_char_rank.get(archaic_ch).copied();
        let best = match (std_r, arch_r) {
            (Some(a), Some(b)) => a.min(b),
            (Some(a), None) => a,
            (None, Some(b)) => b,
            (None, None) => continue,
        };
        hk_char_rank.insert(std_ch.to_string(), best);
        if let Some(a) = arch_r {
            hk_char_rank.insert(archaic_ch.to_string(), a.max(best.saturating_add(5_000)));
        }
    }

    const ESSENTIAL_CANTO_PHRASES: &[(&str, &str, f32)] = &[
        ("香港", "hoeng1 gong2", -1.95),
        ("香港人", "hoeng1 gong2 jan4", -1.85),
        ("我係", "ngo5 hai6", -2.05),
        ("唔該", "m4 goi1", -2.00),
        ("唔該晒", "m4 goi1 saai3", -1.85),
        ("廣東話", "gwong2 dung1 waa2", -1.85),
        ("張學友", "zoeng1 hok6 jau5", -2.10),
        ("有冇", "jau5 mou5", -2.15),
        ("佢哋", "keoi5 dei6", -2.15),
        ("兩個", "loeng5 go3", -2.20),
        ("日本", "jat6 bun2", -2.20),
        ("搭𨋢", "daap3 lip1", -2.30),
        ("搞掂", "gaau2 dim6", -2.15),
        ("多謝", "do1 ze6", -2.15),
        ("對唔住", "deoi3 m4 zyu6", -2.10),
        ("冇問題", "mou5 man6 tai4", -2.10),
        ("粵語", "jyut6 jyu5", -2.20),
        ("飲茶", "jam2 caa4", -2.30),
        ("返工", "faan1 gung1", -2.30),
        ("放工", "fong3 gung1", -2.35),
        ("食飯", "sik6 faan6", -2.25),
        ("阿爸", "aa3 baa4", -2.35),
        ("爸爸", "baa4 baa1", -2.35),
        ("爸媽", "baa1 maa1", -2.40),
        ("電腦", "din6 nou5", -2.30),
        ("點解", "dim2 gaai2", -2.00),
        ("細路", "sai3 lou6", -2.15),
        ("細路仔", "sai3 lou6 zai2", -2.15),
        ("屋企", "uk1 kei2", -2.05),
        ("返屋企", "faan1 uk1 kei2", -2.05),
        ("返嚟", "faan1 lai4", -2.05),
        ("返嚟", "faan1 lei4", -2.08),
        ("出嚟", "ceot1 lai4", -2.05),
        ("出嚟", "ceot1 lei4", -2.08),
        ("過嚟", "gwo3 lai4", -2.10),
        ("過嚟", "gwo3 lei4", -2.12),
        ("真係", "zan1 hai6", -2.00),
        ("依個", "ji1 go3", -2.15),
        ("依家", "ji1 gaa1", -2.10),
        ("而家", "ji4 gaa1", -2.10),
        ("依啲", "ji1 di1", -2.18),
        ("呢個", "nei1 go3", -2.00),
        ("呢啲", "nei1 di1", -2.05),
        ("嗰個", "go2 go3", -2.05),
        ("嗰啲", "go2 di1", -2.08),
        ("只不過", "zi2 bat1 gwo3", -2.15),
        ("因為", "jan1 wai6", -2.00),
        ("以為", "ji5 wai4", -2.15),
        ("乜嘢", "mat1 je5", -2.10),
        ("點樣", "dim2 joeng2", -2.15),
        ("點算", "dim2 syun3", -2.25),
        ("唔好", "m4 hou2", -2.05),
        ("唔係", "m4 hai6", -2.00),
        ("唔知", "m4 zi1", -2.05),
        ("唔使", "m4 sai2", -2.10),
        ("唔駛", "m4 sai2", -2.10),
        ("係咁", "hai6 gam3", -2.05),
        ("係咁", "hai6 gam2", -2.10),
        ("係囉", "hai6 lo1", -2.15),
        ("係喎", "hai6 wo3", -2.18),
        ("係㗎", "hai6 gaa3", -2.15),
        ("冇辦法", "mou5 baan6 faat3", -2.15),
        ("睇吓", "tai2 haa5", -2.10),
        ("執嘢", "zap1 je5", -2.20),
        ("靚湯", "leng3 tong1", -2.25),
        ("咁大", "gam3 daai6", -2.15),
        ("咁好", "gam3 hou2", -2.12),
        ("九龍", "gau2 lung4", -2.15),
        ("新界", "san1 gaai3", -2.15),
        ("中環", "zung1 waan4", -2.15),
        ("旺角", "wong6 gok3", -2.15),
        ("銅鑼灣", "tung4 lo4 waan1", -2.10),
        ("尖沙咀", "zim1 saa1 zeoi2", -2.10),
        ("沙田", "saa1 tin4", -2.20),
        ("荃灣", "cyun4 waan1", -2.20),
        ("元朗", "jyun4 long5", -2.20),
        ("屯門", "tyun4 mun4", -2.20),
        ("觀塘", "gun1 tong4", -2.20),
        ("將軍澳", "zoeng1 gwan1 ou3", -2.15),
        ("大埔", "daai6 bou3", -2.25),
        ("葵涌", "kwai4 cung1", -2.25),
        ("深水埗", "sam1 seoi2 bou2", -2.20),
        ("灣仔", "waan1 zai2", -2.20),
        ("茶餐廳", "caa4 caan1 teng1", -2.25),
        ("叉燒包", "caa1 siu1 baau1", -2.20),
        ("菠蘿包", "bo1 lo4 baau1", -2.30),
        ("打邊爐", "daa2 bin1 lou4", -2.30),
        ("行街", "haang4 gaai1", -2.25),
        ("睇戲", "tai2 hei3", -2.25),
        ("唔好意思", "m4 hou2 ji3 si1", -2.05),
        ("恭喜發財", "gung1 hei2 faat3 coi4", -2.15),
        ("身體健康", "san1 tai2 gin6 hong1", -2.15),
        ("心想事成", "sam1 soeng2 si6 sing4", -2.20),
        ("你好", "nei5 hou2", -1.95),
        ("你哋", "nei5 dei6", -2.05),
        ("我哋", "ngo5 dei6", -1.98),
        ("收工", "sau1 gung1", -2.85),
        ("吹水", "ceoi1 seoi2", -2.90),
        ("埋單", "maai4 daan1", -2.85),
        ("搭車", "daap3 ce1", -2.90),
        ("塞車", "sak1 ce1", -2.95),
        ("打風", "daa2 fung1", -2.95),
        ("堂食", "tong4 sik6", -2.95),
        ("外賣", "ngoi6 maai6", -2.85),
        ("小巴", "siu2 baa1", -2.90),
        ("港鐵", "gong2 tit3", -2.88),
        ("密碼", "mat6 maa5", -2.95),
        ("宵夜", "siu1 je2", -2.95),
        ("早唞", "zou2 tau2", -2.95),
        ("執笠", "zap1 lap1", -3.00),
        ("傾偈", "king1 gai2", -2.85),
        ("凍檸茶", "dung3 ning4 caa4", -2.65),
        ("凍檸水", "dung3 ning4 seoi2", -2.75),
        ("西多士", "sai1 do1 si2", -2.70),
        ("菠蘿油", "bo1 lo4 jau2", -2.80),
        ("紅磡", "hung4 ham3", -2.85),
        ("佐敦", "zo2 deon1", -2.88),
        ("天水圍", "tin1 seoi2 wai4", -2.80),
        ("油麻地", "jau4 maa4 dei2", -2.80),
        ("土瓜灣", "tou2 gwaa1 waan1", -2.65),
        ("大角咀", "daai6 gok3 zeoi2", -2.65),
        ("九龍灣", "gau2 lung4 waan1", -2.65),
        ("九龍塘", "gau2 lung4 tong4", -2.65),
        ("青衣", "cing1 ji1", -2.35),
        ("西貢", "sai1 gung3", -2.55),
        ("薄扶林", "bok6 fu4 lam4", -2.75),
        ("慈雲山", "ci4 wan4 saan1", -2.75),
    ];
    for &(phrase, reading, sc) in ESSENTIAL_CANTO_PHRASES {
        let mut bases = Vec::new();
        let mut tones = Vec::new();
        for tok in reading.split_whitespace() {
            if let Some((b, t)) = split_jyutping_syllable(tok) {
                bases.push(b);
                tones.push(t);
            }
        }
        if bases.len() == phrase.chars().count() {
            let bk = bases.join("-");
            let q = format!("{CANTONESE_KEY_PREFIX}{bk}");
            insert_unigram_floor(unigrams, &q, phrase, sc, -0.25);
            record_phrase_tones(&mut phrase_tones, &bk, phrase, &tones);
        }
    }

    // Post-Cantonese constituent-morpheme floor: everyday BMP characters appearing in >= 25
    // distinct cooked `@C:` phrases (e.g. bound morpheme `麼` in 什麼/甚麼/這麼/那麼/怎麼/多麼,
    // `魔`, `摩`) receive a floor on their dominant reading (`-6.35`) and a modest floor (`-7.15`)
    // on already-attested secondary readings so they stay above obscure glyphs (`仫`, `耱`, `劘`,
    // `饝`, `髍`, `懡`) in both `@C:` and Yale `-h` (`@CT:*4/5/6`) lookups.
    let mut phrase_char_counts: BTreeMap<char, u32> = BTreeMap::new();
    let mut phrase_char_toned_counts: BTreeMap<(char, String, u8), u32> = BTreeMap::new();
    for (bk, word_map) in &phrase_tones {
        let bases: Vec<&str> = bk.split('-').collect();
        for (word, tset) in word_map {
            let chars: Vec<char> = word.chars().collect();
            if chars.len() < 2 || chars.len() != bases.len() {
                continue;
            }
            for &ch in &chars {
                if (0x4E00..=0x9FFF).contains(&(ch as u32)) {
                    *phrase_char_counts.entry(ch).or_insert(0) += 1;
                }
            }
            if let Some(first_ts) = tset.iter().next() {
                for ((&ch, &base), tb) in chars.iter().zip(bases.iter()).zip(first_ts.bytes()) {
                    if (0x4E00..=0x9FFF).contains(&(ch as u32)) && (b'1'..=b'6').contains(&tb) {
                        *phrase_char_toned_counts
                            .entry((ch, base.to_string(), tb - b'0'))
                            .or_insert(0) += 1;
                    }
                }
            }
        }
    }
    let mut morpheme_floors: Vec<(String, String, f32)> = Vec::new();
    let mut best_reading_for_char: BTreeMap<char, (String, u8, u32)> = BTreeMap::new();
    for ((ch, base, tone), cnt) in phrase_char_toned_counts {
        best_reading_for_char
            .entry(ch)
            .and_modify(|e| {
                if cnt > e.2 || (cnt == e.2 && (base.as_str(), tone) < (e.0.as_str(), e.1)) {
                    *e = (base.clone(), tone, cnt);
                }
            })
            .or_insert((base, tone, cnt));
    }
    for (&ch, &total_cnt) in &phrase_char_counts {
        if total_cnt < 25 {
            continue;
        }
        let ch_str = ch.to_string();
        if let Some((dom_base, dom_tone, dom_cnt)) = best_reading_for_char.get(&ch) {
            if *dom_cnt >= 10 || (*dom_cnt as u64) * 2 >= (total_cnt as u64) {
                let q = format!("{CANTONESE_KEY_PREFIX}{dom_base}");
                let tk = format!("{CANTONESE_TONED_PREFIX}{dom_base}{dom_tone}");
                if unigrams.get(&q).map_or(false, |m| m.contains_key(&ch_str)) {
                    morpheme_floors.push((q, ch_str.clone(), -6.35));
                }
                if unigrams.get(&tk).map_or(false, |m| m.contains_key(&ch_str)) {
                    morpheme_floors.push((tk, ch_str.clone(), -6.35));
                }
            }
        }
        if let Some(readings) = rev_readings.get(&ch_str) {
            for r in readings {
                if let Some((base, Some(t))) = split_jyutping_syllable(r) {
                    let tk = format!("{CANTONESE_TONED_PREFIX}{base}{t}");
                    if unigrams.get(&tk).map_or(false, |m| m.contains_key(&ch_str)) {
                        morpheme_floors.push((tk, ch_str.clone(), -7.15));
                    }
                }
            }
        }
    }
    let mut morpheme_boosted = 0usize;
    for (q, ch_str, floor) in morpheme_floors {
        if let Some(e) = unigrams.get_mut(&q).and_then(|m| m.get_mut(&ch_str)) {
            if e.0 < floor {
                e.0 = floor;
                morpheme_boosted += 1;
            }
        }
    }
    println!(
        "[KeyKeyDbCooker] Constituent-morpheme floor (>=25 phrases): {morpheme_boosted} entries raised"
    );

    // Replay spoken-HK phrase tones (`CanCLID/expressions` & `HKCanCor`) into `phrase_tones`
    // strictly AFTER the dictionary-calibrated `Constituent-morpheme floor` so `@CP:` retains
    // full spoken tone fidelity without inflating single-char morpheme counts (`啪`/`帕` vs `柏`).
    for (bk, word, tones) in &extra_spoken_phrase_tones {
        record_phrase_tones(&mut phrase_tones, bk, word, tones);
    }

    // Build `(char, base) -> {tones}` from finalized `@CR:` readings so `@CP:` emits the exact
    // minimal delta for compound changed-tone (`pinjam`) and polyphonic-character phrases.
    let mut char_base_tones: HashMap<(String, String), BTreeSet<u8>> =
        HashMap::with_capacity(rev_readings.len());
    for (ch, readings) in &rev_readings {
        for r in readings {
            if let Some((b, Some(t))) = split_jyutping_syllable(r) {
                char_base_tones
                    .entry((ch.clone(), b))
                    .or_default()
                    .insert(t);
            }
        }
    }

    // Emit `@CR:<char>` reverse-lookup index (1 space-joined entry per char)
    let mut rev_cnt = 0usize;
    for (ch, readings) in rev_readings {
        if !readings.is_empty() {
            let rk = format!("{CANTONESE_REV_PREFIX}{ch}");
            insert_unigram_max(unigrams, &rk, &readings.join(" "), 0.0, 0.0);
            rev_cnt += 1;
        }
    }

    // Emit `@CP:<bases>` exact-equivalence phrase-tone delta index (chunked <= 4096 bytes/entry).
    let mut cp_cnt = 0usize;
    for (bk, word_map) in phrase_tones {
        let bases: Vec<&str> = bk.split('-').collect();
        let mut tokens: Vec<String> = Vec::new();
        for (word, actual_tset) in word_map {
            let chars: Vec<char> = word.chars().collect();
            if chars.len() != bases.len() || actual_tset.is_empty() {
                continue;
            }
            let mut prod_size: usize = 1;
            let mut per_pos: Vec<Option<&BTreeSet<u8>>> = Vec::with_capacity(chars.len());
            for (ch, &b) in chars.iter().zip(bases.iter()) {
                let s = char_base_tones.get(&(ch.to_string(), b.to_string()));
                let len = s.map(|set| set.len()).unwrap_or(0);
                prod_size = prod_size.saturating_mul(len);
                per_pos.push(s);
            }
            let all_in = actual_tset.iter().all(|ts| {
                ts.bytes().zip(per_pos.iter()).all(|(tb, opt_s)| {
                    (b'1'..=b'6').contains(&tb)
                        && opt_s.map(|s| s.contains(&(tb - b'0'))).unwrap_or(false)
                })
            });
            if !(prod_size == actual_tset.len() && all_in) {
                let joined: Vec<&str> = actual_tset.iter().map(|s| s.as_str()).collect();
                tokens.push(format!("{word}:{}", joined.join("/")));
            }
        }
        if tokens.is_empty() {
            continue;
        }
        let cp_key = format!("{CANTONESE_PHRASE_TONES_PREFIX}{bk}");
        let mut chunk = String::new();
        for tok in tokens {
            if !chunk.is_empty() && chunk.len() + 1 + tok.len() > 4096 {
                insert_unigram_max(unigrams, &cp_key, &chunk, 0.0, 0.0);
                cp_cnt += 1;
                chunk.clear();
            }
            if !chunk.is_empty() {
                chunk.push(' ');
            }
            chunk.push_str(&tok);
        }
        if !chunk.is_empty() {
            insert_unigram_max(unigrams, &cp_key, &chunk, 0.0, 0.0);
            cp_cnt += 1;
        }
    }

    // Emit top 20,000 Cantonese compound bigrams + up to 25,000 spoken HK sentence bigrams + core anchors
    canto_derived_bigrams.sort_by(|a, b| {
        b.0.partial_cmp(&a.0)
            .unwrap_or(std::cmp::Ordering::Equal)
            .then_with(|| a.2.cmp(&b.2))
    });
    canto_derived_bigrams.truncate(20_000);
    let mut canto_bi_cnt = 0usize;
    for (_, full_q, w1, q2, w2, prob) in canto_derived_bigrams {
        if unigrams.get(&q2).map(|m| m.contains_key(&w2)).unwrap_or(false) {
            insert_bigram_max(bigrams, &full_q, &w1, &q2, &w2, prob);
            canto_bi_cnt += 1;
        }
    }

    // Spoken HK Cantonese sentence-level word-to-word bigrams (`HKCanCor` 3x + `CTCPC` 1x),
    // normalized to modern HK orthography and anchored to `top_uni(curr_q)` so 2-char phrases stay intact.
    let spoken_bi_cnt = ingest_and_calibrate_spoken_canto_bigrams(cantonese_dir, unigrams, bigrams)?;
    canto_bi_cnt += spoken_bi_cnt;

    for &(prev, q2, curr) in &[
        ("我係", "@C:hoeng-gong-jan", "香港人"),
        ("我係", "@C:hoeng-gong", "香港"),
        ("唔該", "@C:saai", "晒"),
    ] {
        insert_bigram_max(bigrams, &format!("@C:ctx {q2}"), prev, q2, curr, -0.35);
        canto_bi_cnt += 1;
    }

    println!(
        "[KeyKeyDbCooker] Cantonese lexicon cooked: @CR={rev_cnt}, @CP={cp_cnt}, canto_bigrams={canto_bi_cnt} (spoken_hk={spoken_bi_cnt})"
    );

    // 5. Build Generic-cj5-hk-cin (`倉頡五代（香港）`, MIT Jackchows/Cangjie5)
    let cj_keynames = build_cangjie_keynames();
    let mut cj5_entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut cj5_nfc_maps: HashMap<String, HashMap<String, usize>> = HashMap::new();
    let mut cj5_loaded_from_file = false;
    if let Some(dir) = cantonese_dir {
        let cj5_path = dir.join("Cangjie5_HK.txt");
        if cj5_path.is_file() {
            let text =
                fs::read_to_string(&cj5_path).map_err(|e| format!("read Cangjie5_HK.txt: {e}"))?;
            let mut past_header = false;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if !past_header {
                    if line.starts_with("----------") {
                        past_header = true;
                    }
                    continue;
                }
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let cols: Vec<&str> = line.split_whitespace().collect();
                if cols.len() < 2 {
                    continue;
                }
                let c0 = cols[0];
                let c1 = cols[1];
                let is_cj = |s: &str| {
                    !s.is_empty() && s.len() <= 5 && s.bytes().all(|b| b.is_ascii_alphabetic())
                };
                let pair = if c0.chars().count() == 1 && !c0.is_ascii() && is_cj(c1) {
                    Some((c1.to_ascii_lowercase(), c0.to_string()))
                } else if is_cj(c0) && c1.chars().count() == 1 && !c1.is_ascii() {
                    Some((c0.to_ascii_lowercase(), c1.to_string()))
                } else {
                    None
                };
                if let Some((code, ch)) = pair {
                    if contains_legacy_brand(&ch) || is_private_use_tofu(&ch) {
                        continue;
                    }
                    let bucket = cj5_entries.entry(code.clone()).or_default();
                    let nfc_pos = cj5_nfc_maps.entry(code).or_default();
                    push_bucket_dedup_nfc(bucket, nfc_pos, ch);
                }
            }
            if !cj5_entries.is_empty() {
                cj5_loaded_from_file = true;
            }
        }
    }
    if !cj5_loaded_from_file {
        // Offline `--from-source-only` fallback: clone Cangjie 3 and overlay essential Cangjie 5 HK codes.
        cj5_entries = cj3_fallback.entries.clone();
        for &(code, ch) in &[
            ("qmb", "青"), ("yvwv", "裏"), ("tqu", "着"), ("hda", "香"), ("etcu", "港"),
            ("rhpu", "嘅"), ("oss", "佢"), ("rmmr", "唔"), ("rhai", "啲"), ("rkm", "咗"),
            ("hqi", "我"), ("ohvf", "係"), ("onf", "你"), ("cjjyt", "𨋢"),
        ] {
            let bucket = cj5_entries.entry(code.to_string()).or_default();
            if !bucket.iter().any(|x| x == ch) {
                bucket.insert(0, ch.to_string());
            }
        }
    }
    // Sort multi-item Cangjie 5 buckets by HK Cantonese frequency.
    for vals in cj5_entries.values_mut() {
        if vals.len() > 1 {
            let mut indexed: Vec<(usize, String)> = vals.drain(..).enumerate().collect();
            indexed.sort_by_key(|(idx, ch)| hk_sort_key(ch, &hk_char_rank, *idx));
            *vals = indexed.into_iter().map(|(_, ch)| ch).collect();
        }
    }

    let mut cj5_table = CinTable {
        id: "Generic-cj5-hk-cin".to_string(),
        ename: "Cangjie5HK".to_string(),
        cname: "倉頡五代（香港）".to_string(),
        tcname: "倉頡五代（香港）".to_string(),
        scname: "仓颉五代（香港）".to_string(),
        selkey: "123456789".to_string(),
        endkey: String::new(),
        case_sensitive: false,
        max_keystroke: None,
        auto_compose: None,
        keynames: cj_keynames.clone(),
        entries: cj5_entries,
        reverse: HashMap::new(),
        structural_punct_mask: 0,
    };
    rebuild_cin_reverse(&mut cj5_table);

    // 6. Derive Generic-simplex5-hk-cin (`速成五代（香港）`) from Cangjie 5 HK, sorted by HK frequency.
    //    Seed `z*` buckets strictly FIRST with classic MIT OpenVanilla Quick punctuation/symbols
    //    (from `quick3_table`) and `Cangjie5_HK` `zx*` symbols before any `z*` CJK Compatibility
    //    Ideographs or Kangxi Radicals, and skip HK frequency re-sorting on `z*` buckets so `zb` -> `，`,
    //    `zc` -> `、` `︴` `﹀` `①..⑩`, `zd` -> `。` `﹏` `「`, and `zx` -> `︱` `︾` `‵` always lead Page 1.
    let mut q5_entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut q5_nfc_maps: HashMap<String, HashMap<String, usize>> = HashMap::new();
    for (code, vals) in &quick3_table.entries {
        if !code.starts_with('z') {
            continue;
        }
        let bucket = q5_entries.entry(code.clone()).or_default();
        let nfc_pos = q5_nfc_maps.entry(code.clone()).or_default();
        for ch in vals {
            if is_private_use_tofu(ch) || contains_legacy_brand(ch) {
                continue;
            }
            push_bucket_dedup_nfc(bucket, nfc_pos, ch.clone());
        }
    }
    let mut fold_cj5_into_q5 = |only_zx: bool| {
        for (code, vals) in &cj5_table.entries {
            let is_zx = code.starts_with("zx");
            if is_zx != only_zx {
                continue;
            }
            let b = code.as_bytes();
            let qkey = if b.len() <= 2 {
                code.clone()
            } else {
                let mut s = String::with_capacity(2);
                s.push(b[0] as char);
                s.push(b[b.len() - 1] as char);
                s
            };
            let bucket = q5_entries.entry(qkey.clone()).or_default();
            let nfc_pos = q5_nfc_maps.entry(qkey).or_default();
            for ch in vals {
                if is_private_use_tofu(ch) {
                    continue;
                }
                push_bucket_dedup_nfc(bucket, nfc_pos, ch.clone());
            }
        }
    };
    fold_cj5_into_q5(true);
    fold_cj5_into_q5(false);
    for (qkey, vals) in &mut q5_entries {
        if qkey.starts_with('z') || vals.len() <= 1 {
            continue;
        }
        let mut indexed: Vec<(usize, String)> = vals.drain(..).enumerate().collect();
        indexed.sort_by_key(|(idx, ch)| hk_sort_key(ch, &hk_char_rank, *idx));
        *vals = indexed.into_iter().map(|(_, ch)| ch).collect();
    }
    let mut simplex5_table = CinTable {
        id: "Generic-simplex5-hk-cin".to_string(),
        ename: "Quick5HK".to_string(),
        cname: "速成五代（香港）".to_string(),
        tcname: "速成五代（香港）".to_string(),
        scname: "速成五代（香港）".to_string(),
        selkey: "123456789".to_string(),
        endkey: String::new(),
        case_sensitive: false,
        max_keystroke: None,
        auto_compose: None,
        keynames: cj_keynames,
        entries: q5_entries,
        reverse: HashMap::new(),
        structural_punct_mask: 0,
    };
    rebuild_cin_reverse(&mut simplex5_table);

    // 7. Build Generic-stroke5-cin (`五筆畫`, CC0-1.0 yuetyam/jyutping stroke.txt, canonical `hspnz`)
    let mut stroke_entries: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut stroke_nfc_maps: HashMap<String, HashMap<String, usize>> = HashMap::new();
    let mut stroke_loaded_from_file = false;
    if let Some(dir) = cantonese_dir {
        let st_path = dir.join("stroke.txt");
        if st_path.is_file() {
            let text =
                fs::read_to_string(&st_path).map_err(|e| format!("read stroke.txt: {e}"))?;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let cols: Vec<&str> = line.split_whitespace().collect();
                if cols.len() < 2 {
                    continue;
                }
                let pair = if cols[0].chars().count() == 1 && !cols[0].is_ascii() {
                    normalize_stroke_code(cols[1]).map(|c| (c, cols[0].to_string()))
                } else if cols[1].chars().count() == 1 && !cols[1].is_ascii() {
                    normalize_stroke_code(cols[0]).map(|c| (c, cols[1].to_string()))
                } else {
                    None
                };
                if let Some((code, ch)) = pair {
                    if contains_legacy_brand(&ch) || is_private_use_tofu(&ch) {
                        continue;
                    }
                    let bucket = stroke_entries.entry(code.clone()).or_default();
                    let nfc_pos = stroke_nfc_maps.entry(code).or_default();
                    push_bucket_dedup_nfc(bucket, nfc_pos, ch);
                }
            }
            if !stroke_entries.is_empty() {
                stroke_loaded_from_file = true;
            }
        }
    }
    if !stroke_loaded_from_file {
        // Offline `--from-source-only` essential 5-stroke fallback (canonical h=一 s=丨 p=丿 n=丶 z=乛)
        for &(code, ch) in &[
            ("h", "一"), ("hh", "二"), ("hhh", "三"), ("hs", "十"), ("pn", "人"),
            ("hpn", "大"), ("spn", "小"), ("szh", "口"), ("szhh", "日"), ("pzhh", "月"),
            ("hspn", "木"), ("szpn", "水"), ("nppn", "火"), ("hsh", "土"), ("szs", "山"),
            ("szhs", "中"), ("phspnszhh", "香"), ("nnhshhspnzszh", "港"),
            ("phshzpn", "我"), ("pspzspnh", "係"), ("pspzspn", "你"),
            ("pshzhh", "佢"), ("szhhszhsh", "唔"),
        ] {
            stroke_entries
                .entry(code.to_string())
                .or_default()
                .push(ch.to_string());
        }
    }
    for vals in stroke_entries.values_mut() {
        if vals.len() > 1 {
            let mut indexed: Vec<(usize, String)> = vals.drain(..).enumerate().collect();
            indexed.sort_by_key(|(idx, ch)| hk_sort_key(ch, &hk_char_rank, *idx));
            *vals = indexed.into_iter().map(|(_, ch)| ch).collect();
        }
    }
    let mut stroke5_table = CinTable {
        id: "Generic-stroke5-cin".to_string(),
        ename: "Stroke5".to_string(),
        cname: "五筆畫".to_string(),
        tcname: "五筆畫".to_string(),
        scname: "五笔画".to_string(),
        selkey: "123456789".to_string(),
        endkey: String::new(),
        case_sensitive: false,
        max_keystroke: None,
        auto_compose: None,
        keynames: build_stroke5_keynames(),
        entries: stroke_entries,
        reverse: HashMap::new(),
        structural_punct_mask: 0,
    };
    rebuild_cin_reverse(&mut stroke5_table);

    println!(
        "[KeyKeyDbCooker] HK system .cin tables cooked: cj5_hk={} keys, simplex5_hk={} keys, stroke5={} keys",
        cj5_table.entries.len(),
        simplex5_table.entries.len(),
        stroke5_table.entries.len()
    );

    Ok((
        vec![
            (cj5_table, true),
            (simplex5_table, false),
            (stroke5_table, true),
        ],
        spoken_word_hits,
    ))
}

fn write_cin_table_to_sqlite(
    db: &SqliteDb,
    cin: &CinTable,
    create_value_index: bool,
) -> Result<(), String> {
    let tbl = &cin.id;
    let esc = tbl.replace('"', "\"\"");
    db.execute(&format!("DROP TABLE IF EXISTS \"{esc}\""))?;
    db.execute(&format!("CREATE TABLE \"{esc}\" (key TEXT, value TEXT)"))?;
    db.execute("BEGIN")?;
    {
        let mut ins = db.prepare(&format!("INSERT INTO \"{esc}\" (key, value) VALUES (?, ?)"))?;
        let mut insert_pair = |k: &str, v: &str| -> Result<(), String> {
            ins.reset();
            ins.bind_text(1, k)?;
            ins.bind_text(2, v)?;
            ins.step()?;
            Ok(())
        };
        if !cin.ename.is_empty() {
            insert_pair("__property_ename", &cin.ename)?;
        }
        if !cin.cname.is_empty() {
            insert_pair("__property_cname", &cin.cname)?;
        }
        if !cin.tcname.is_empty() {
            insert_pair("__property_tcname", &cin.tcname)?;
        }
        if !cin.scname.is_empty() {
            insert_pair("__property_scname", &cin.scname)?;
        }
        if !cin.selkey.is_empty() {
            insert_pair("__property_selkey", &cin.selkey)?;
        }
        if !cin.endkey.is_empty() {
            insert_pair("__property_endkey", &cin.endkey)?;
        }
        if cin.case_sensitive {
            insert_pair("__property_keep_key_case", "1")?;
        }
        if let Some(mk) = cin.max_keystroke {
            insert_pair("__property_max_keystroke", &mk.to_string())?;
        }
        if let Some(ac) = cin.auto_compose {
            insert_pair("__property_auto_compose", if ac { "1" } else { "0" })?;
        }
        for (kn, kv) in &cin.keynames {
            insert_pair(&format!("__property_keyname-{kn}"), kv)?;
        }
        for (k, vals) in &cin.entries {
            for v in vals {
                insert_pair(k, v)?;
            }
        }
    }
    db.execute("COMMIT")?;
    db.execute(&format!(
        "CREATE INDEX IF NOT EXISTS \"{esc}-index-on-key\" ON \"{esc}\" (key)"
    ))?;
    if create_value_index {
        db.execute(&format!(
            "CREATE INDEX IF NOT EXISTS \"{esc}-index-on-value\" ON \"{esc}\" (value)"
        ))?;
    }
    Ok(())
}

fn build_cantonese_anchor_index(
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    spoken_word_hits: &HashMap<String, u32>,
) {
    // Explicit noise floors:
    // - `ANCHOR_MIN_PROB_FLOOR` (-5.55, length-neutralized by `+ 0.25 * (char_len - 2)`): keeps
    //   100% of `ESSENTIAL_CANTO_PHRASES` (-1.85..-3.00), `CanCLID/expressions` (-4.35..-4.30),
    //   boosted `HKCanCor`/`CTCPC` spoken phrases (-4.45..-2.25, evaluated AFTER boost), and common
    //   `YuetYam`/`Rime` HK phrases (incl. 3-char `做起嘢` -5.09 >= -5.30 & 4-char `地下鐵路` -5.00 >= -5.05)
    //   while pruning the obscure unweighted low-frequency tail (all full phrases remain 100% intact in `@C:`).
    // - `ANCHOR_TOP_K` (36): exposes 4 full 9-key candidate pages per `@CI:` bucket (exceeding both
    //   `BlendedMixed` 32-entry scan and `SmartCantonese` 8-entry abbreviation cap).
    const ANCHOR_MIN_PROB_FLOOR: f32 = -5.55;
    const ANCHOR_TOP_K: usize = 36;

    let mut max_word_prob: HashMap<String, f32> = HashMap::new();
    if !spoken_word_hits.is_empty() {
        for (q, bucket) in unigrams.iter() {
            let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
                continue;
            };
            if bk.starts_with("@ny:") || !bk.contains('-') {
                continue;
            }
            for (word, &(prob, _)) in bucket {
                max_word_prob
                    .entry(word.clone())
                    .and_modify(|m| {
                        if prob > *m {
                            *m = prob;
                        }
                    })
                    .or_insert(prob);
            }
        }
    }

    let mut grouped: BTreeMap<String, HashMap<String, (String, f32)>> = BTreeMap::new();
    for (q, bucket) in unigrams.iter() {
        let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
            continue;
        };
        if bk.starts_with("@ny:") || !bk.contains('-') {
            continue;
        }
        let bases: Vec<&str> = bk.split('-').collect();
        let Some(code) = jyutping_bases_to_onset_code(&bases) else {
            continue;
        };
        let char_len = bases.len();
        let eff_floor = ANCHOR_MIN_PROB_FLOOR + 0.25 * (char_len.saturating_sub(2) as f32);
        for (word, &(prob, _)) in bucket {
            if word.chars().count() != char_len
                || !word.chars().all(is_cjk_char)
                || is_private_use_tofu(word)
                || contains_legacy_brand(word)
            {
                continue;
            }
            let mut ci_prob = prob;
            if let Some(&hits) = spoken_word_hits.get(word) {
                let max_p = max_word_prob.get(word).copied().unwrap_or(prob);
                if hits >= 2 && prob >= max_p - 0.45 {
                    let len_bonus = 0.18 * (char_len.saturating_sub(2) as f32);
                    let spoken_ci_floor =
                        (-4.55 + 0.72 * ((hits as f32) + 1.0).log10() + len_bonus)
                            .clamp(-4.45, -2.25);
                    if spoken_ci_floor > ci_prob {
                        ci_prob = spoken_ci_floor;
                    }
                }
            }
            if ci_prob < eff_floor {
                continue;
            }
            let entry_map = grouped.entry(code.clone()).or_default();
            entry_map
                .entry(word.clone())
                .and_modify(|cur| {
                    if ci_prob > cur.1 {
                        *cur = (bk.to_string(), ci_prob);
                    }
                })
                .or_insert_with(|| (bk.to_string(), ci_prob));
        }
    }

    let mut group_count = 0usize;
    let mut entry_count = 0usize;
    for (code, word_map) in grouped {
        let mut ranked: Vec<(String, String, f32)> = word_map
            .into_iter()
            .map(|(word, (bk, prob))| (word, bk, prob))
            .collect();
        ranked.sort_by(|a, b| {
            b.2.partial_cmp(&a.2)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| a.0.cmp(&b.0))
        });
        ranked.truncate(ANCHOR_TOP_K);
        if ranked.is_empty() {
            continue;
        }
        let ci_key = format!("{CANTONESE_ANCHOR_PREFIX}{code}");
        let bucket = unigrams.entry(ci_key).or_default();
        group_count += 1;
        for (word, bk, prob) in ranked {
            bucket.insert(format!("{word}\t{bk}"), (prob, 0.0));
            entry_count += 1;
        }
    }
    println!(
        "[KeyKeyDbCooker] Built Cantonese phonological anchor index (@CI:): {group_count} keys, {entry_count} phrase rows"
    );
}

fn parse_unihan_codepoint(tok: &str) -> Option<char> {
    let hex = tok.strip_prefix("U+")?;
    let val = u32::from_str_radix(hex, 16).ok()?;
    char::from_u32(val)
}

/// Single canonical OpenCC S->T->HK + HK EDB 《常用字字形表》 normalization owner.
struct OpenCcHkMaps {
    st_chars: HashMap<char, char>,
    st_phrases: HashMap<String, String>,
    hk_regional_phrases: HashMap<String, String>,
    hk_var_chars: HashMap<char, char>,
    hk_var_phrases: HashMap<String, String>,
    max_st_phrase_len: usize,
    max_hk_reg_len: usize,
    max_hk_var_len: usize,
}

fn greedy_replace_opencc(
    input: &str,
    phrases: &HashMap<String, String>,
    max_phrase_len: usize,
    chars: &HashMap<char, char>,
) -> String {
    let chs: Vec<char> = input.chars().collect();
    let n = chs.len();
    let mut out = String::with_capacity(input.len());
    let mut i = 0usize;
    let mut buf = String::with_capacity(24);
    while i < n {
        let mut matched = false;
        if max_phrase_len >= 2 && !phrases.is_empty() {
            let max_l = max_phrase_len.min(n - i);
            for len in (2..=max_l).rev() {
                buf.clear();
                for &c in &chs[i..i + len] {
                    buf.push(c);
                }
                if let Some(rep) = phrases.get(&buf) {
                    out.push_str(rep);
                    i += len;
                    matched = true;
                    break;
                }
            }
        }
        if !matched {
            let ch = chs[i];
            out.push(chars.get(&ch).copied().unwrap_or(ch));
            i += 1;
        }
    }
    out
}

impl OpenCcHkMaps {
    fn convert_hk_variants(&self, input: &str) -> String {
        greedy_replace_opencc(input, &self.hk_var_phrases, self.max_hk_var_len, &self.hk_var_chars)
    }

    fn convert_s2hk(&self, input: &str) -> String {
        let t = greedy_replace_opencc(input, &self.st_phrases, self.max_st_phrase_len, &self.st_chars);
        let hk_reg = if self.hk_regional_phrases.is_empty() {
            t
        } else {
            greedy_replace_opencc(&t, &self.hk_regional_phrases, self.max_hk_reg_len, &HashMap::new())
        };
        self.convert_hk_variants(&hk_reg)
    }
}

fn load_opencc_hk_maps(opencc_dir: Option<&Path>) -> OpenCcHkMaps {
    let mut maps = OpenCcHkMaps {
        st_chars: HashMap::new(),
        st_phrases: HashMap::new(),
        hk_regional_phrases: HashMap::new(),
        hk_var_chars: HashMap::new(),
        hk_var_phrases: HashMap::new(),
        max_st_phrase_len: 0,
        max_hk_reg_len: 0,
        max_hk_var_len: 0,
    };

    if let Some(dir) = opencc_dir {
        if let Ok(text) = fs::read_to_string(dir.join("STCharacters.txt")) {
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((lhs, rhs)) = line.split_once('\t') else {
                    continue;
                };
                let mut lit = lhs.trim().chars();
                let (Some(sc), None) = (lit.next(), lit.next()) else {
                    continue;
                };
                if let Some(first_tok) = rhs.split_whitespace().next() {
                    let mut rit = first_tok.chars();
                    if let (Some(tc), None) = (rit.next(), rit.next()) {
                        maps.st_chars.insert(sc, tc);
                    }
                }
            }
        }
        if let Ok(text) = fs::read_to_string(dir.join("STPhrases.txt")) {
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((lhs, rhs)) = line.split_once('\t') else {
                    continue;
                };
                let src = lhs.trim();
                let Some(dst) = rhs.split_whitespace().next() else {
                    continue;
                };
                let clen = src.chars().count();
                if clen >= 2 {
                    maps.max_st_phrase_len = maps.max_st_phrase_len.max(clen);
                    maps.st_phrases.insert(src.to_string(), dst.to_string());
                }
            }
        }
        if let Ok(text) = fs::read_to_string(dir.join("HKPhrases.txt")) {
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((lhs, rhs)) = line.split_once('\t') else {
                    continue;
                };
                let src = lhs.trim();
                let Some(dst) = rhs.split_whitespace().next() else {
                    continue;
                };
                let clen = src.chars().count();
                if clen >= 2 {
                    maps.max_hk_reg_len = maps.max_hk_reg_len.max(clen);
                    maps.hk_regional_phrases.insert(src.to_string(), dst.to_string());
                }
            }
        }
        if let Ok(hkv_text) = fs::read_to_string(dir.join("HKVariants.txt")) {
            for raw in hkv_text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((lhs, rhs)) = line.split_once('\t') else {
                    continue;
                };
                let mut lit = lhs.trim().chars();
                let (Some(src), None) = (lit.next(), lit.next()) else {
                    continue;
                };
                // Explicitly preserve EDB 《常用字字形表》 distinctions:
                // keep 線 (never 綫), keep 說/為/偽/眾, and split 著/着 strictly by reading.
                if matches!(src, '線' | '說' | '為' | '偽' | '眾' | '著' | '着') {
                    continue;
                }
                if let Some(first_tok) = rhs.split_whitespace().next() {
                    let mut rit = first_tok.chars();
                    if let (Some(dst), None) = (rit.next(), rit.next()) {
                        if !matches!(dst, '綫' | '爲' | '僞' | '衆') {
                            maps.hk_var_chars.insert(src, dst);
                        }
                    }
                }
            }
        }
        if let Ok(hkp_text) = fs::read_to_string(dir.join("HKVariantsPhrases.txt")) {
            for raw in hkp_text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((lhs, rhs)) = line.split_once('\t') else {
                    continue;
                };
                let src = lhs.trim();
                let Some(dst) = rhs.split_whitespace().next() else {
                    continue;
                };
                let clen = src.chars().count();
                if clen >= 2
                    && clen == dst.chars().count()
                    && !dst.contains('綫')
                    && !dst.contains('爲')
                    && !dst.contains('僞')
                    && !dst.contains('衆')
                    && !dst.contains("着名")
                    && !dst.contains("着作")
                {
                    maps.max_hk_var_len = maps.max_hk_var_len.max(clen);
                    maps.hk_var_phrases.insert(src.to_string(), dst.to_string());
                }
            }
        }
    }

    // Enforce core HK EDB 《常用字字形表》 normalizations unconditionally (even offline).
    for (src, dst) in [
        ('衛', '衞'),
        ('麵', '麪'),
        ('裡', '裏'),
        ('溫', '温'),
        ('群', '羣'),
        ('峰', '峯'),
        ('床', '牀'),
        ('綫', '線'),
    ] {
        maps.hk_var_chars.insert(src, dst);
    }
    maps
}

/// Normalizes academic HKCanCor spoken particles to modern HK Cantonese orthography.
/// Reading-aware for `𡃉`: maps to `㗎` when aligned with Jyutping base `gaa`, else `嘅`.
fn normalize_hkcancor_academic_word(word: &str, bases: Option<&[&str]>) -> String {
    let mut out = String::with_capacity(word.len());
    for (idx, ch) in word.chars().enumerate() {
        let mapped = match ch {
            '噉' => '咁',
            '𠻺' => '呀',
            '𡃉' => {
                if bases.and_then(|b| b.get(idx)).copied() == Some("gaa") {
                    '㗎'
                } else {
                    '嘅'
                }
            }
            '嚹' => '啦',
            '囖' => '囉',
            '吖' => '呀',
            '爲' => '為',
            '僞' => '偽',
            '衆' => '眾',
            '喫' => '吃',
            '个' => '個',
            other => other,
        };
        out.push(mapped);
    }
    out
}

fn contains_academic_hkcancor_glyph(s: &str) -> bool {
    s.chars()
        .any(|c| matches!(c, '噉' | '𠻺' | '𡃉' | '嚹' | '囖' | '吖'))
}

fn calibrate_spoken_canto_bigrams(
    hkcancor_raw: &HashMap<(String, String, String), u32>,
    ctcpc_raw: &HashMap<(String, String, String), u32>,
    unigrams: &BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    max_entries: usize,
) -> Vec<(String, String, String, f32, u32)> {
    let mut combined: HashMap<(String, String, String), u32> = HashMap::new();
    for (k, &cnt) in hkcancor_raw {
        if cnt >= 2 {
            let slot = combined.entry(k.clone()).or_insert(0);
            *slot = slot.saturating_add(cnt.saturating_mul(3));
        }
    }
    for (k, &cnt) in ctcpc_raw {
        if cnt >= 3 {
            let slot = combined.entry(k.clone()).or_insert(0);
            *slot = slot.saturating_add(cnt);
        }
    }

    let mut prev_total: HashMap<String, u64> = HashMap::new();
    let mut by_prev_q: HashMap<(String, String), Vec<(String, u32)>> = HashMap::new();
    for ((prev, curr_q, curr_w), w_cnt) in combined {
        if w_cnt < 6
            || contains_academic_hkcancor_glyph(&prev)
            || contains_academic_hkcancor_glyph(&curr_w)
        {
            continue;
        }
        *prev_total.entry(prev.clone()).or_insert(0) += w_cnt as u64;
        by_prev_q
            .entry((prev, curr_q))
            .or_default()
            .push((curr_w, w_cnt));
    }

    // Index `@C:` readings + stored backoff strictly for `prev` words appearing in spoken bigrams
    // so calibration can enforce reading-aligned phrase preservation (`prev_uni + bi < phrase_p + 0.65`)
    // even for weaker attested `@C:` phrases without duplicating backoff constants.
    let mut prev_readings: HashMap<&str, Vec<(&str, f32, f32)>> =
        HashMap::with_capacity(prev_total.len());
    for (q, bucket) in unigrams.iter() {
        let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
            continue;
        };
        if bk.starts_with("@ny:") {
            continue;
        }
        for (word, &(prob, backoff)) in bucket {
            if prev_total.contains_key(word.as_str()) {
                prev_readings
                    .entry(word.as_str())
                    .or_default()
                    .push((bk, prob, backoff));
            }
        }
    }

    let mut calibrated: Vec<(String, String, String, f32, u32)> = Vec::new();
    for ((prev, curr_q), mut cands) in by_prev_q {
        let Some(bucket) = unigrams.get(&curr_q) else {
            continue;
        };
        let Some(top_uni) = bucket
            .values()
            .map(|&(p, _)| p)
            .fold(None, |acc: Option<f32>, p| Some(acc.map_or(p, |m| m.max(p))))
        else {
            continue;
        };
        let prev_tot = prev_total.get(&prev).copied().unwrap_or(1).max(1);
        let curr_bk = curr_q.strip_prefix(CANTONESE_KEY_PREFIX);
        let p_reads = prev_readings.get(prev.as_str());
        let default_backoff = if prev.chars().count() <= 1 { -0.30f32 } else { -0.25f32 };
        let prev_max_backoff = p_reads
            .and_then(|v| {
                v.iter()
                    .map(|&(_, _, b)| b)
                    .fold(None, |acc: Option<f32>, b| Some(acc.map_or(b, |m| m.max(b))))
            })
            .unwrap_or(default_backoff);
        cands.sort_by(|a, b| b.1.cmp(&a.1).then_with(|| a.0.cmp(&b.0)));

        for (rank, (curr_w, w_cnt)) in cands.into_iter().take(2).enumerate() {
            let Some(&(curr_uni, _)) = bucket.get(&curr_w) else {
                continue;
            };
            let cond_lp = ((w_cnt as f64) / (prev_tot as f64)).log10() as f32;
            let strength = 0.55 * (((w_cnt as f32).log10() - 0.778) / 1.722).clamp(0.0, 1.0)
                + 0.45 * ((cond_lp + 2.8) / 2.0).clamp(0.0, 1.0);
            let offset = if rank == 0 {
                -0.05 + 0.35 * strength
            } else {
                -0.15 + 0.25 * strength
            };
            let mut bi = (top_uni + offset).max(curr_uni - 0.20).clamp(-4.80, -0.55);

            // Preserve attested multi-char `@C:` phrases (including weaker phrases) across every
            // reading-aligned `@C:<prev_bk>-<curr_bk>` entry with a 0.05 log10 safety margin
            // (`phrase_p + 0.65 > prev_uni + bi`). Skip emission if the bound is at/below normal
            // backoff or below the `-4.80` floor (never let the floor override the phrase bound).
            if let (Some(cbk), Some(reads)) = (curr_bk, p_reads) {
                let phrase_w = format!("{prev}{curr_w}");
                let mut phrase_cap: Option<f32> = None;
                for &(pbk, prev_uni, _) in reads {
                    let pq = format!("{CANTONESE_KEY_PREFIX}{pbk}-{cbk}");
                    if let Some(&(phrase_p, _)) = unigrams.get(&pq).and_then(|m| m.get(&phrase_w)) {
                        let cap = phrase_p - prev_uni + 0.60;
                        phrase_cap = Some(phrase_cap.map_or(cap, |m| m.min(cap)));
                    }
                }
                if let Some(cap) = phrase_cap {
                    let backoff_floor = curr_uni + prev_max_backoff;
                    if cap <= backoff_floor || cap < -4.80 {
                        continue;
                    }
                    bi = bi.min(cap);
                }
            }
            calibrated.push((prev.clone(), curr_q.clone(), curr_w, bi, w_cnt));
        }
    }

    calibrated.sort_by(|a, b| {
        b.4.cmp(&a.4)
            .then_with(|| b.3.partial_cmp(&a.3).unwrap_or(std::cmp::Ordering::Equal))
            .then_with(|| a.0.cmp(&b.0))
            .then_with(|| a.1.cmp(&b.1))
            .then_with(|| a.2.cmp(&b.2))
    });
    calibrated.truncate(max_entries);
    calibrated
}

fn ingest_and_calibrate_spoken_canto_bigrams(
    cantonese_dir: Option<&Path>,
    unigrams: &BTreeMap<String, BTreeMap<String, (f32, f32)>>,
    bigrams: &mut BTreeMap<(String, String, String), (String, f32)>,
) -> Result<usize, String> {
    let Some(dir) = cantonese_dir else {
        return Ok(0);
    };

    // Build finalized attested `@C:` word -> best qstring map (len 1..=4).
    let mut word_best_q: HashMap<String, (String, f32)> = HashMap::with_capacity(180_000);
    for (q, bucket) in unigrams.iter() {
        let Some(bk) = q.strip_prefix(CANTONESE_KEY_PREFIX) else {
            continue;
        };
        if bk.starts_with("@ny:") {
            continue;
        }
        for (word, &(prob, _)) in bucket {
            let clen = word.chars().count();
            if (1..=4).contains(&clen) && word.chars().all(is_cjk_char) {
                word_best_q
                    .entry(word.clone())
                    .and_modify(|e| {
                        if prob > e.1 || (prob == e.1 && q.as_str() < e.0.as_str()) {
                            *e = (q.clone(), prob);
                        }
                    })
                    .or_insert_with(|| (q.clone(), prob));
            }
        }
    }

    let mut hkcancor_raw: HashMap<(String, String, String), u32> = HashMap::new();
    let hk_bi_path = dir.join("hkcancor_bigrams.tsv");
    if hk_bi_path.is_file() {
        let text = fs::read_to_string(&hk_bi_path)
            .map_err(|e| format!("read hkcancor_bigrams.tsv: {e}"))?;
        for raw in text.lines() {
            let line = raw.trim_start_matches('\u{FEFF}').trim();
            if line.is_empty() {
                continue;
            }
            let cols: Vec<&str> = line.split('\t').collect();
            if cols.len() < 5 {
                continue;
            }
            let Ok(cnt) = cols[4].trim().parse::<u32>() else {
                continue;
            };
            if cnt < 2 {
                continue;
            }
            let prev_bases: Vec<&str> = cols[1].split('-').collect();
            let curr_bases: Vec<&str> = cols[3].split('-').collect();
            let prev_w = normalize_hkcancor_academic_word(&normalize_nfc(cols[0].trim()), Some(&prev_bases));
            let curr_w = normalize_hkcancor_academic_word(&normalize_nfc(cols[2].trim()), Some(&curr_bases));
            if !word_best_q.contains_key(&prev_w) {
                continue;
            }
            let cand_q = format!("{CANTONESE_KEY_PREFIX}{}", cols[3].trim());
            let resolved_q = if unigrams.get(&cand_q).map_or(false, |m| m.contains_key(&curr_w)) {
                cand_q
            } else if let Some((best_q, _)) = word_best_q.get(&curr_w) {
                best_q.clone()
            } else {
                continue;
            };
            let slot = hkcancor_raw.entry((prev_w, resolved_q, curr_w)).or_insert(0);
            *slot = slot.saturating_add(cnt);
        }
    }

    let mut ctcpc_raw: HashMap<(String, String, String), u32> = HashMap::new();
    let ctcpc_path = dir.join("ctcpc_sents.txt");
    if ctcpc_path.is_file() {
        let text = fs::read_to_string(&ctcpc_path)
            .map_err(|e| format!("read ctcpc_sents.txt for spoken bigrams: {e}"))?;
        let mut cjk_run: Vec<char> = Vec::with_capacity(64);
        let mut cand_buf = String::with_capacity(24);
        let mut flush_bi = |run: &mut Vec<char>, out: &mut HashMap<(String, String, String), u32>| {
            if run.len() >= 2 {
                let mut idx = 0usize;
                let mut prev_w: Option<String> = None;
                while idx < run.len() {
                    let max_l = 4usize.min(run.len() - idx);
                    let mut matched_w: Option<String> = None;
                    for len in (1..=max_l).rev() {
                        cand_buf.clear();
                        for &c in &run[idx..idx + len] {
                            cand_buf.push(c);
                        }
                        if word_best_q.contains_key(&cand_buf) {
                            matched_w = Some(cand_buf.clone());
                            idx += len;
                            break;
                        }
                    }
                    let Some(raw_w) = matched_w else {
                        prev_w = None;
                        idx += 1;
                        continue;
                    };
                    let norm_w = normalize_hkcancor_academic_word(&raw_w, None);
                    let Some((curr_q, _)) = word_best_q.get(&norm_w) else {
                        prev_w = None;
                        continue;
                    };
                    if let Some(ref pw) = prev_w {
                        let key = (pw.clone(), curr_q.clone(), norm_w.clone());
                        let slot = out.entry(key).or_insert(0);
                        *slot = slot.saturating_add(1);
                    }
                    prev_w = Some(norm_w);
                }
            }
            run.clear();
        };
        for ch in text.chars() {
            if is_cjk_char(ch) {
                cjk_run.push(ch);
            } else if !cjk_run.is_empty() {
                flush_bi(&mut cjk_run, &mut ctcpc_raw);
            }
        }
        if !cjk_run.is_empty() {
            flush_bi(&mut cjk_run, &mut ctcpc_raw);
        }
    }

    let calibrated = calibrate_spoken_canto_bigrams(&hkcancor_raw, &ctcpc_raw, unigrams, 25_000);
    let mut inserted = 0usize;
    for (prev_w, curr_q, curr_w, prob, _) in calibrated {
        insert_bigram_max(bigrams, &format!("@C:ctx {curr_q}"), &prev_w, &curr_q, &curr_w, prob);
        inserted += 1;
    }
    Ok(inserted)
}

fn build_edb_hanyu_pinyin_corpus(
    unihan_dir: Option<&Path>,
    mcbopomofo_dir: Option<&Path>,
    opencc_dir: Option<&Path>,
    opencc_hk: &OpenCcHkMaps,
    cantonese_dir: Option<&Path>,
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
) -> Result<(), String> {
    // Collect existing Traditional Mandarin single-char scores (`phrase.occ`-calibrated) from
    // non-`@` unigrams so single-char ranking inherits real Traditional Chinese corpus frequency.
    let mut mand_char_score: HashMap<char, f32> = HashMap::new();
    for (q, vals) in unigrams.iter() {
        if is_special_lexicon_key(q) || !is_single_syllable_key(q) {
            continue;
        }
        for (w, &(prob, _)) in vals {
            let mut it = w.chars();
            if let (Some(ch), None) = (it.next(), it.next()) {
                if is_cjk_char(ch) {
                    mand_char_score
                        .entry(ch)
                        .and_modify(|s| {
                            if prob > *s {
                                *s = prob;
                            }
                        })
                        .or_insert(prob);
                }
            }
        }
    }

    // 1. Parse OpenCC TSCharacters.txt (S->T mapping + strict Simplified-only detection);
    //    HK EDB glyph normalization reuses the shared `opencc_hk: &OpenCcHkMaps` SSOT.
    let mut trad_keys: HashSet<char> = HashSet::new();
    let mut simp_to_trad: HashMap<char, Vec<char>> = HashMap::new();
    let mut simp_targets_ne: HashSet<char> = HashSet::new();

    if let Some(dir) = opencc_dir {
        if let Ok(ts_text) = fs::read_to_string(dir.join("TSCharacters.txt")) {
            for raw in ts_text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((lhs, rhs)) = line.split_once('\t') else {
                    continue;
                };
                let mut lit = lhs.trim().chars();
                let (Some(tc), None) = (lit.next(), lit.next()) else {
                    continue;
                };
                trad_keys.insert(tc);
                for tok in rhs.split_whitespace() {
                    let mut rit = tok.chars();
                    if let (Some(sc), None) = (rit.next(), rit.next()) {
                        let list = simp_to_trad.entry(sc).or_default();
                        if !list.contains(&tc) {
                            list.push(tc);
                        }
                        if sc != tc {
                            simp_targets_ne.insert(sc);
                        }
                    }
                }
            }
        }
    }

    let normalize_edb_word = |word: &str, syls: &[(&str, u8)]| -> String {
        let base_word = opencc_hk
            .hk_var_phrases
            .get(word)
            .map(|s| s.as_str())
            .unwrap_or(word);
        let mut out = String::with_capacity(base_word.len());
        for (i, ch) in base_word.chars().enumerate() {
            if ch == '著' || ch == '着' {
                if let Some(&(base, _)) = syls.get(i) {
                    if base == "zhu" {
                        out.push('著');
                        continue;
                    } else if matches!(base, "zhe" | "zhao" | "zhuo") {
                        out.push('着');
                        continue;
                    }
                }
            }
            if let Some(&mapped) = opencc_hk.hk_var_chars.get(&ch) {
                out.push(mapped);
            } else {
                out.push(ch);
            }
        }
        out
    };

    // 2. Parse Unicode 16.0.0 Unihan (`kHKGlyph`, `kTGHZ2013`, `kMandarin`, `kHanyuPinlu`, `kXHC1983`, `kHanyuPinyin`)
    let mut hk_glyphs: HashSet<char> = HashSet::new();
    let mut tghz_raw: HashMap<char, Vec<(&'static str, u8)>> = HashMap::new();
    let mut mandarin_cn: HashMap<char, (&'static str, u8)> = HashMap::new();
    let mut cn_ne_tw: HashMap<char, ((&'static str, u8), (&'static str, u8))> = HashMap::new();
    let mut pinlu_raw: HashMap<char, Vec<(&'static str, u8, u64)>> = HashMap::new();
    let mut xhc_raw: HashMap<char, Vec<(&'static str, u8)>> = HashMap::new();
    let mut hypy_raw: HashMap<char, Vec<(&'static str, u8)>> = HashMap::new();

    let mut unihan_loaded = false;
    if let Some(dir) = unihan_dir {
        let dict_path = dir.join("Unihan_DictionaryLikeData.txt");
        if dict_path.is_file() {
            let text = fs::read_to_string(&dict_path)
                .map_err(|e| format!("read Unihan_DictionaryLikeData.txt: {e}"))?;
            for line in text.lines() {
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let mut cols = line.split('\t');
                let (Some(cp_s), Some(field)) = (cols.next(), cols.next()) else {
                    continue;
                };
                if field == "kHKGlyph" {
                    if let Some(ch) = parse_unihan_codepoint(cp_s) {
                        hk_glyphs.insert(ch);
                    }
                }
            }
        }
        let readings_path = dir.join("Unihan_Readings.txt");
        if readings_path.is_file() {
            let text = fs::read_to_string(&readings_path)
                .map_err(|e| format!("read Unihan_Readings.txt: {e}"))?;
            for line in text.lines() {
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let mut cols = line.split('\t');
                let (Some(cp_s), Some(field), Some(val)) = (cols.next(), cols.next(), cols.next())
                else {
                    continue;
                };
                let Some(ch) = parse_unihan_codepoint(cp_s) else {
                    continue;
                };
                if !is_cjk_char(ch) {
                    continue;
                }
                match field {
                    "kTGHZ2013" => {
                        let list = tghz_raw.entry(ch).or_default();
                        for tok in val.split_whitespace() {
                            if let Some((_, py)) = tok.split_once(':') {
                                if let Some((b, Some(t))) = parse_pinyin_syllable_diacritic(py, true) {
                                    if !list.contains(&(b, t)) {
                                        list.push((b, t));
                                    }
                                }
                            }
                        }
                    }
                    "kMandarin" => {
                        let toks: Vec<&str> = val.split_whitespace().collect();
                        if let Some(&first) = toks.first() {
                            if let Some((b_cn, Some(t_cn))) =
                                parse_pinyin_syllable_diacritic(first, true)
                            {
                                mandarin_cn.insert(ch, (b_cn, t_cn));
                                if let Some(&second) = toks.get(1) {
                                    if let Some((b_tw, Some(t_tw))) =
                                        parse_pinyin_syllable_diacritic(second, true)
                                    {
                                        if (b_cn, t_cn) != (b_tw, t_tw) {
                                            cn_ne_tw.insert(ch, ((b_cn, t_cn), (b_tw, t_tw)));
                                        }
                                    }
                                }
                            }
                        }
                    }
                    "kHanyuPinlu" => {
                        let list = pinlu_raw.entry(ch).or_default();
                        for tok in val.split_whitespace() {
                            if let Some((py, rest)) = tok.split_once('(') {
                                let cnt = rest
                                    .trim_end_matches(')')
                                    .parse::<u64>()
                                    .unwrap_or(1)
                                    .max(1);
                                if let Some((b, Some(t))) = parse_pinyin_syllable_diacritic(py, true) {
                                    list.push((b, t, cnt));
                                }
                            }
                        }
                    }
                    "kXHC1983" => {
                        let list = xhc_raw.entry(ch).or_default();
                        for tok in val.split_whitespace() {
                            if let Some((_, py)) = tok.split_once(':') {
                                if let Some((b, Some(t))) = parse_pinyin_syllable_diacritic(py, true) {
                                    if !list.contains(&(b, t)) {
                                        list.push((b, t));
                                    }
                                }
                            }
                        }
                    }
                    "kHanyuPinyin" => {
                        let list = hypy_raw.entry(ch).or_default();
                        for tok in val.split_whitespace() {
                            if let Some((_, pys)) = tok.split_once(':') {
                                for py in pys.split(',') {
                                    if let Some((b, Some(t))) =
                                        parse_pinyin_syllable_diacritic(py, true)
                                    {
                                        if !list.contains(&(b, t)) {
                                            list.push((b, t));
                                        }
                                    }
                                }
                            }
                        }
                    }
                    _ => {}
                }
            }
            unihan_loaded = !mandarin_cn.is_empty() || !tghz_raw.is_empty();
        }
    }

    // Strict Simplified-only character filter: excludes PRC Simplified-only glyphs (`卫`, `国`, `汉`)
    // from default Traditional output while keeping every HK/Traditional char (`面`, `邨`, `衞`, `麪`, etc.).
    let strict_simp_only: HashSet<char> = simp_targets_ne
        .into_iter()
        .filter(|ch| {
            !trad_keys.contains(ch)
                && !hk_glyphs.contains(ch)
                && !mand_char_score.contains_key(ch)
        })
        .collect();

    // Propagate Simplified `kTGHZ2013` and `kHanyuPinlu` frequencies onto their Traditional counterparts.
    let mut tghz_trad: HashMap<char, Vec<(&'static str, u8)>> = HashMap::new();
    for (&ch, list) in &tghz_raw {
        if !strict_simp_only.contains(&ch) {
            let dst = tghz_trad.entry(ch).or_default();
            for &r in list {
                if !dst.contains(&r) {
                    dst.push(r);
                }
            }
        }
        if let Some(trads) = simp_to_trad.get(&ch) {
            for &tc in trads {
                if strict_simp_only.contains(&tc) {
                    continue;
                }
                let dst = tghz_trad.entry(tc).or_default();
                for &r in list {
                    if !dst.contains(&r) {
                        dst.push(r);
                    }
                }
            }
        }
    }

    let mut pinlu_trad: HashMap<char, HashMap<(&'static str, u8), u64>> = HashMap::new();
    for (&ch, list) in &pinlu_raw {
        let mut add_to = |target: char| {
            if strict_simp_only.contains(&target) {
                return;
            }
            let m = pinlu_trad.entry(target).or_default();
            for &(b, t, cnt) in list {
                let e = m.entry((b, t)).or_insert(0);
                if cnt > *e {
                    *e = cnt;
                }
            }
        };
        add_to(ch);
        if let Some(trads) = simp_to_trad.get(&ch) {
            for &tc in trads {
                add_to(tc);
            }
        }
    }

    // 3. Emit single-character `@P:`, `@PT:`, `@PR:` entries (with HK EDB priority & guards)
    let mut all_trad_chars: BTreeSet<char> = BTreeSet::new();
    for &c in tghz_trad
        .keys()
        .chain(mandarin_cn.keys())
        .chain(xhc_raw.keys())
        .chain(hypy_raw.keys())
    {
        if is_cjk_char(c) && !strict_simp_only.contains(&c) {
            all_trad_chars.insert(c);
        }
    }

    let mut primary_reading_for_char: HashMap<char, (&'static str, u8)> = HashMap::new();
    let mut py_char_count = 0usize;
    let mut py_rev_count = 0usize;

    let push_py_reading =
        |readings: &mut Vec<(&'static str, u8, f32)>, b: &'static str, t: u8, bonus: f32| {
            if let Some(existing) = readings.iter_mut().find(|x| x.0 == b && x.1 == t) {
                if bonus > existing.2 {
                    existing.2 = bonus;
                }
            } else {
                readings.push((b, t, bonus));
            }
        };

    for ch in all_trad_chars {
        let mut readings: Vec<(&'static str, u8, f32)> = Vec::new();

        if let Some(cn_r) = mandarin_cn.get(&ch) {
            push_py_reading(&mut readings, cn_r.0, cn_r.1, 0.35);
        }
        if let Some(list) = tghz_trad.get(&ch) {
            for (idx, &(b, t)) in list.iter().enumerate() {
                push_py_reading(&mut readings, b, t, if idx == 0 { 0.30 } else { 0.05 });
            }
        }
        if let Some(pmap) = pinlu_trad.get(&ch) {
            for (&(b, t), &cnt) in pmap {
                let b_log = ((cnt as f64).log10() as f32 * 0.15).clamp(0.0, 0.70);
                push_py_reading(&mut readings, b, t, b_log);
            }
        }
        if let Some(list) = xhc_raw.get(&ch) {
            for (idx, &(b, t)) in list.iter().enumerate() {
                push_py_reading(&mut readings, b, t, if idx == 0 { 0.10 } else { -0.15 });
            }
        }
        if readings.is_empty() {
            if let Some(list) = hypy_raw.get(&ch) {
                for (idx, &(b, t)) in list.iter().enumerate() {
                    push_py_reading(&mut readings, b, t, if idx == 0 { -0.20 } else { -0.50 });
                }
            }
        }

        // Explicit EDB Putonghua reading guards:
        match ch {
            '着' => {
                readings.retain(|r| r.0 != "zhu");
                push_py_reading(&mut readings, "zhe", 5, 0.85);
                push_py_reading(&mut readings, "zhao", 2, 0.75);
                push_py_reading(&mut readings, "zhuo", 2, 0.65);
                push_py_reading(&mut readings, "zhao", 1, 0.45);
            }
            '著' => {
                readings.retain(|r| r.0 == "zhu");
                push_py_reading(&mut readings, "zhu", 4, 0.85);
            }
            '綠' => {
                // Strict ü=v rule: keep 綠 on `lv4` (never `lu`) for orthodox EDB spelling.
                readings.retain(|r| r.0 == "lv");
                push_py_reading(&mut readings, "lv", 4, 0.80);
            }
            '一' => {
                push_py_reading(&mut readings, "yi", 1, 0.90);
                push_py_reading(&mut readings, "yi", 2, 0.70);
                push_py_reading(&mut readings, "yi", 4, 0.70);
            }
            '不' => {
                push_py_reading(&mut readings, "bu", 4, 0.90);
                push_py_reading(&mut readings, "bu", 2, 0.70);
            }
            '邨' => push_py_reading(&mut readings, "cun", 1, 0.95),
            '埗' => push_py_reading(&mut readings, "bu", 4, 0.95),
            '鰂' => push_py_reading(&mut readings, "zei", 2, 0.95),
            _ => {}
        }

        if readings.is_empty() {
            continue;
        }

        // Base character frequency from Pinlu (Putonghua corpus) + McBopomofo Traditional corpus
        let max_pinlu = pinlu_trad
            .get(&ch)
            .and_then(|m| m.values().copied().max())
            .unwrap_or(0);
        let pinlu_score = if max_pinlu > 0 {
            (((max_pinlu as f64) / 2_500_000.0).log10() as f32).clamp(-7.50, -1.20)
        } else {
            -8.20
        };
        let mand_score = mand_char_score.get(&ch).copied().unwrap_or(-8.50);
        let mut base_score = pinlu_score.max(mand_score);

        // HK EDB 《常用字字形表》 (kHKGlyph) priority (+0.45) & rare Ext-A/Plane-2+ floor (-9.20)
        let is_hk = hk_glyphs.contains(&ch);
        let cp = ch as u32;
        if is_hk {
            base_score += 0.45;
        } else if !(0x4E00..=0x9FFF).contains(&cp) {
            base_score = base_score.min(-9.20);
        }

        // HK EDB variant priority: prefer HK standard forms (`衞`/`麪`/`裏`/`温`/`羣`/`峯`/`牀`/`線`)
        // ahead of Taiwan/archaic forms (`衛`/`麵`/`裡`/`溫`/`群`/`峰`/`床`/`綫`/`爲`/`僞`/`衆`).
        match ch {
            '衞' | '麪' | '裏' | '温' | '羣' | '峯' | '牀' | '線' => base_score += 0.55,
            '衛' | '麵' | '裡' | '溫' | '群' | '峰' | '床' | '綫' => base_score -= 0.45,
            '爲' | '僞' | '衆' | '喫' | '个' => base_score -= 2.50,
            '邨' | '埗' | '鰂' => base_score = base_score.max(-2.20),
            '綠' => base_score = base_score.max(-2.60),
            _ => {}
        }

        readings.sort_by(|a, b| {
            b.2.partial_cmp(&a.2)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| (a.0, a.1).cmp(&(b.0, b.1)))
        });
        primary_reading_for_char.insert(ch, (readings[0].0, readings[0].1));

        let ch_str = ch.to_string();
        let mut rev_diacritics: Vec<String> = Vec::new();
        for (idx, &(base, tone, r_bonus)) in readings.iter().enumerate() {
            let sc = (base_score + r_bonus - (idx as f32) * 0.15).clamp(-9.60, -0.10);
            let p_key = format!("{PINYIN_KEY_PREFIX}{base}");
            let pt_key = format!("{PINYIN_TONED_PREFIX}{base}{tone}");
            insert_unigram_max(unigrams, &p_key, &ch_str, sc, 0.0);
            insert_unigram_max(unigrams, &pt_key, &ch_str, sc, 0.0);
            if rev_diacritics.len() < 4 {
                let d = format_pinyin_diacritic(base, tone);
                if !rev_diacritics.contains(&d) {
                    rev_diacritics.push(d);
                }
            }
        }
        if !rev_diacritics.is_empty() {
            let pr_key = format!("{PINYIN_REV_PREFIX}{ch_str}");
            insert_unigram_max(unigrams, &pr_key, &rev_diacritics.join(" "), 0.0, 0.0);
            py_rev_count += 1;
        }
        py_char_count += 1;
    }

    // 4. Multi-character Putonghua + HK written vocabulary (`2..=4` chars)
    //    Exclude Taiwan-only Guoyu readings for explicit 《普通話異讀詞審音表》 divergences.
    let tw_only_excluded: HashSet<(&str, &str)> = [
        ("le-se", "垃圾"),
        ("gua-niu", "蝸牛"),
        ("bao-gua", "包括"),
        ("yi-ti", "液體"),
        ("jiao-se", "角色"),
        ("shui-fu", "說服"),
        ("qi-e", "企鵝"),
    ]
    .into_iter()
    .collect();
    let tw_only_toned_excluded: HashSet<(&str, &str)> = [
        ("xing1-qi2", "星期"),
        ("wei2-feng1", "微風"),
        ("wei2-xian3", "危險"),
        ("yan2-jiu4", "研究"),
        ("fa4-guo2", "法國"),
        ("ya3-zhou1", "亞洲"),
        ("you3-yi2", "友誼"),
        ("tu2-ran2", "突然"),
        ("fu4-za4", "複雜"),
    ]
    .into_iter()
    .collect();

    let mut py_word_count = 0usize;
    let mut py_toned_word_count = 0usize;
    if let Some(mc_dir) = mcbopomofo_dir {
        let map_path = mc_dir.join("BPMFMappings.txt");
        let occ_path = mc_dir.join("phrase.occ");
        if map_path.is_file() && occ_path.is_file() {
            let occ_text = fs::read_to_string(&occ_path)
                .map_err(|e| format!("read phrase.occ for pinyin: {e}"))?;
            let mut occ_map: HashMap<String, i64> = HashMap::with_capacity(200_000);
            let mut norm: f64 = 0.0;
            for line in occ_text.lines() {
                let trimmed = line.trim_start_matches('\u{FEFF}').trim();
                if trimmed.is_empty() || trimmed.starts_with('#') {
                    continue;
                }
                let mut parts = trimmed.split_whitespace();
                let (Some(phrase), Some(cnt_s)) = (parts.next(), parts.next()) else {
                    continue;
                };
                if let Ok(cnt) = cnt_s.parse::<i64>() {
                    if cnt > 0 {
                        *occ_map.entry(phrase.to_string()).or_insert(0) += cnt;
                        let clen = phrase.chars().count().clamp(1, 8) as i32;
                        norm += 2.7f64.powi(clen - 1) * (cnt as f64);
                    }
                }
            }
            if norm < 1.0 {
                norm = 1.0;
            }

            let map_text = fs::read_to_string(&map_path)
                .map_err(|e| format!("read BPMFMappings.txt for pinyin: {e}"))?;
            for line in map_text.lines() {
                let trimmed = line.trim_start_matches('\u{FEFF}').trim();
                if trimmed.is_empty() || trimmed.starts_with('#') {
                    continue;
                }
                let parts: Vec<&str> = trimmed.split_whitespace().collect();
                if parts.len() < 3 {
                    continue;
                }
                let raw_word = parts[0];
                if contains_legacy_brand(raw_word)
                    || contains_unsolicited_assoc_profanity(raw_word)
                    || is_colloquial_excluded_from_written(raw_word)
                {
                    continue;
                }
                let chars: Vec<char> = raw_word.chars().collect();
                let syl_tokens = &parts[1..];
                if !(2..=4).contains(&chars.len())
                    || syl_tokens.len() != chars.len()
                    || !chars.iter().all(|&c| is_cjk_char(c))
                {
                    continue;
                }
                let occ = occ_map.get(raw_word).copied().unwrap_or(0);
                let min_occ = if chars.len() == 2 { 2 } else { 5 };
                if occ < min_occ {
                    continue;
                }

                let mut syls: Vec<(&'static str, u8)> = Vec::with_capacity(chars.len());
                let mut ok = true;
                for (&ch, &tok) in chars.iter().zip(syl_tokens.iter()) {
                    let syl = BopomofoSyllable::from_composed_string(tok);
                    let Some((mut b, mut t)) = bopomofo_syllable_to_canonical_pinyin(syl) else {
                        ok = false;
                        break;
                    };
                    // Heteronym-safe Taiwan -> Putonghua remapping:
                    // only remap when Unihan kMandarin marks CN != TW AND kTGHZ2013 excludes TW.
                    if let Some(&(cn_r, tw_r)) = cn_ne_tw.get(&ch) {
                        if (b, t) == tw_r {
                            let tw_allowed_in_cn = tghz_trad
                                .get(&ch)
                                .map(|list| list.contains(&tw_r))
                                .unwrap_or(false);
                            if !tw_allowed_in_cn {
                                b = cn_r.0;
                                t = cn_r.1;
                            }
                        }
                    }
                    syls.push((b, t));
                }
                if !ok {
                    continue;
                }

                let word = normalize_edb_word(raw_word, &syls);
                let base_key: String = syls.iter().map(|s| s.0).collect::<Vec<_>>().join("-");
                let toned_key: String = syls
                    .iter()
                    .map(|s| format!("{}{}", s.0, s.1))
                    .collect::<Vec<_>>()
                    .join("-");

                if (tw_only_excluded.contains(&(base_key.as_str(), word.as_str()))
                    && word != "企鵝")
                    || tw_only_toned_excluded.contains(&(toned_key.as_str(), word.as_str()))
                {
                    continue;
                }
                // Guard `企鵝` (TW `qi4-e2` vs Putonghua `qi3-e2`): skip `qi4-e2` toned key.
                if word == "企鵝" && toned_key == "qi4-e2" {
                    continue;
                }

                let scaled = 2.7f64.powi((chars.len() as i32) - 1) * (occ as f64);
                let sc = (scaled / norm).log10().clamp(-8.50, -0.20) as f32;
                let p_key = format!("{PINYIN_KEY_PREFIX}{base_key}");
                insert_unigram_max(unigrams, &p_key, &word, sc, 0.0);
                py_word_count += 1;

                if occ >= 150 {
                    let pt_key = format!("{PINYIN_TONED_PREFIX}{toned_key}");
                    insert_unigram_max(unigrams, &pt_key, &word, sc, 0.0);
                    py_toned_word_count += 1;
                }
            }
        }
    }

    // 5. Harvest written Hong Kong community vocabulary from rime-cantonese (excluding spoken slang)
    if let Some(c_dir) = cantonese_dir {
        let words_yaml = c_dir.join("jyut6ping3.words.dict.yaml");
        if words_yaml.is_file() && !primary_reading_for_char.is_empty() {
            if let Ok(text) = fs::read_to_string(&words_yaml) {
                let mut in_body = false;
                for raw in text.lines() {
                    let line = raw.trim_start_matches('\u{FEFF}').trim();
                    if !in_body {
                        if line == "..." {
                            in_body = true;
                        }
                        continue;
                    }
                    if line.is_empty() || line.starts_with('#') {
                        continue;
                    }
                    let cols: Vec<&str> = line.split('\t').collect();
                    let raw_word = cols[0].trim();
                    let chars: Vec<char> = raw_word.chars().collect();
                    if !(2..=4).contains(&chars.len())
                        || !chars.iter().all(|&c| is_cjk_char(c))
                        || contains_legacy_brand(raw_word)
                        || contains_unsolicited_assoc_profanity(raw_word)
                        || is_colloquial_excluded_from_written(raw_word)
                    {
                        continue;
                    }
                    let weight: f64 = cols
                        .get(2)
                        .and_then(|s| s.trim().trim_end_matches('%').parse::<f64>().ok())
                        .unwrap_or(0.0);
                    if weight < 3.0 {
                        continue;
                    }
                    let mut syls: Vec<(&'static str, u8)> = Vec::with_capacity(chars.len());
                    let mut ok = true;
                    for &ch in &chars {
                        if let Some(&r) = primary_reading_for_char.get(&ch) {
                            syls.push(r);
                        } else {
                            ok = false;
                            break;
                        }
                    }
                    if !ok {
                        continue;
                    }
                    let word = normalize_edb_word(raw_word, &syls);
                    let base_key: String = syls.iter().map(|s| s.0).collect::<Vec<_>>().join("-");
                    if tw_only_excluded.contains(&(base_key.as_str(), word.as_str())) {
                        continue;
                    }
                    let p_key = format!("{PINYIN_KEY_PREFIX}{base_key}");
                    // Only seed written HK words gently so established Putonghua words keep precedence.
                    if !unigrams.get(&p_key).map_or(false, |m| m.contains_key(&word)) {
                        let sc = (-5.80 + (weight.log10() as f32 * 0.25)).clamp(-6.20, -4.50);
                        insert_unigram_max(unigrams, &p_key, &word, sc, 0.0);
                        py_word_count += 1;
                    }
                }
            }
        }
    }

    // 6. Curated audited 《普通話異讀詞審音表》 + HK EDB primary curriculum & community words
    //    (Also serves as the deterministic offline `--from-source-only` fallback.)
    const CURATED_EDB_CHARS: &[(&str, &str, u8, f32)] = &[
        ("女", "nv", 3, -1.80),
        ("綠", "lv", 4, -2.10),
        ("旅", "lv", 3, -2.20),
        ("略", "lve", 4, -2.40),
        ("虐", "nve", 4, -2.80),
        ("邨", "cun", 1, -2.20),
        ("埗", "bu", 4, -2.20),
        ("鰂", "zei", 2, -2.20),
        ("衞", "wei", 4, -2.00),
        ("麪", "mian", 4, -2.10),
        ("裏", "li", 3, -1.80),
        ("温", "wen", 1, -2.10),
        ("羣", "qun", 2, -2.20),
        ("峯", "feng", 1, -2.30),
        ("牀", "chuang", 2, -2.30),
        ("線", "xian", 4, -1.90),
        ("着", "zhe", 5, -1.70),
        ("着", "zhao", 2, -1.90),
        ("着", "zhuo", 2, -2.10),
        ("著", "zhu", 4, -1.90),
        ("一", "yi", 1, -1.20),
        ("一", "yi", 2, -1.40),
        ("一", "yi", 4, -1.40),
        ("不", "bu", 4, -1.20),
        ("不", "bu", 2, -1.40),
        ("你", "ni", 3, -1.30),
        ("好", "hao", 3, -1.30),
        ("我", "wo", 3, -1.20),
        ("們", "men", 5, -1.40),
        ("道", "dao", 4, -1.60),
        ("到", "dao", 4, -1.50),
        ("倒", "dao", 3, -1.90),
        ("刀", "dao", 1, -2.00),
        ("西", "xi", 1, -1.70),
        ("安", "an", 1, -1.70),
        ("先", "xian", 1, -1.70),
        ("去", "qu", 4, -1.50),
        ("魚", "yu", 2, -1.90),
        ("居", "ju", 1, -1.90),
        ("需", "xu", 1, -1.80),
    ];
    let mut curated_rev_by_char: BTreeMap<&str, Vec<String>> = BTreeMap::new();
    for &(ch, base, tone, sc) in CURATED_EDB_CHARS {
        let p_key = format!("{PINYIN_KEY_PREFIX}{base}");
        let pt_key = format!("{PINYIN_TONED_PREFIX}{base}{tone}");
        insert_unigram_max(unigrams, &p_key, ch, sc, 0.0);
        insert_unigram_max(unigrams, &pt_key, ch, sc, 0.0);
        let d = format_pinyin_diacritic(base, tone);
        let list = curated_rev_by_char.entry(ch).or_default();
        if list.len() < 4 && !list.contains(&d) {
            list.push(d);
        }
    }
    for (ch, readings) in curated_rev_by_char {
        let pr_key = format!("{PINYIN_REV_PREFIX}{ch}");
        if !unigrams.contains_key(&pr_key) && !readings.is_empty() {
            insert_unigram_max(unigrams, &pr_key, &readings.join(" "), 0.0, 0.0);
            py_rev_count += 1;
        }
    }

    const CURATED_EDB_WORDS: &[(&str, &str, f32)] = &[
        // 《普通話異讀詞審音表》 CN Putonghua vs TW Guoyu divergences
        ("垃圾", "la1-ji1", -1.40),
        ("星期", "xing1-qi1", -1.30),
        ("企鵝", "qi3-e2", -1.60),
        ("微風", "wei1-feng1", -1.60),
        ("危險", "wei1-xian3", -1.50),
        ("研究", "yan2-jiu1", -1.40),
        ("法國", "fa3-guo2", -1.40),
        ("蝸牛", "wo1-niu2", -1.70),
        ("包括", "bao1-kuo4", -1.30),
        ("液體", "ye4-ti3", -1.60),
        ("亞洲", "ya4-zhou1", -1.50),
        ("友誼", "you3-yi4", -1.50),
        ("突然", "tu1-ran2", -1.40),
        ("角色", "jue2-se4", -1.50),
        ("說服", "shuo1-fu2", -1.60),
        ("休息", "xiu1-xi5", -1.40),
        ("複雜", "fu4-za2", -1.50),
        ("知識", "zhi1-shi5", -1.40),
        ("認識", "ren4-shi5", -1.40),
        ("阿姨", "a1-yi2", -1.60),
        ("便宜", "pian2-yi5", -1.50),
        // Textbook tone sandhi (一 / 不)
        ("一個", "yi2-ge4", -1.10),
        ("一個", "yi1-ge4", -1.20),
        ("一起", "yi4-qi3", -1.20),
        ("一起", "yi1-qi3", -1.30),
        ("不是", "bu2-shi4", -1.10),
        ("不是", "bu4-shi4", -1.20),
        ("不要", "bu2-yao4", -1.15),
        ("不要", "bu4-yao4", -1.25),
        // HK EDB 《常用字字形表》 + reading-split 着 vs 著
        ("衞生", "wei4-sheng1", -1.35),
        ("麪包", "mian4-bao1", -1.35),
        ("麪條", "mian4-tiao2", -1.50),
        ("麪粉", "mian4-fen3", -1.55),
        ("裏面", "li3-mian4", -1.30),
        ("温暖", "wen1-nuan3", -1.45),
        ("温度", "wen1-du4", -1.45),
        ("温習", "wen1-xi2", -1.45),
        ("人羣", "ren2-qun2", -1.55),
        ("山峯", "shan1-feng1", -1.60),
        ("起牀", "qi3-chuang2", -1.50),
        ("着火", "zhao2-huo3", -1.50),
        ("着急", "zhao2-ji2", -1.40),
        ("着手", "zhuo2-shou3", -1.50),
        ("着陸", "zhuo2-lu4", -1.55),
        ("穿着", "chuan1-zhuo2", -1.50),
        ("接着", "jie1-zhe5", -1.40),
        ("跟着", "gen1-zhe5", -1.40),
        ("著名", "zhu4-ming2", -1.35),
        ("著作", "zhu4-zuo4", -1.45),
        // HK community & primary school terms
        ("八達通", "ba1-da2-tong1", -1.60),
        ("飲茶", "yin3-cha2", -1.65),
        ("酒樓", "jiu3-lou2", -1.60),
        ("的士", "di1-shi4", -1.65),
        ("洗手間", "xi3-shou3-jian1", -1.55),
        ("蛋撻", "dan4-ta4", -1.70),
        ("菠蘿包", "bo1-luo2-bao1", -1.70),
        ("課室", "ke4-shi4", -1.55),
        ("屋邨", "wu1-cun1", -1.65),
        ("深水埗", "shen1-shui3-bu4", -1.60),
        ("鰂魚涌", "zei2-yu2-chong1", -1.70),
        ("香港", "xiang1-gang3", -1.15),
        ("普通話", "pu3-tong1-hua4", -1.30),
        ("漢語拼音", "han4-yu3-pin1-yin1", -1.30),
        ("你好", "ni3-hao3", -1.10),
        ("電腦", "dian4-nao3", -1.30),
        ("學校", "xue2-xiao4", -1.25),
        ("老師", "lao3-shi1", -1.25),
        ("同學", "tong2-xue2", -1.25),
        ("中文", "zhong1-wen2", -1.25),
        ("西安", "xi1-an1", -1.50),
        ("方案", "fang1-an4", -1.40),
        ("反感", "fan3-gan3", -1.60),
        ("皮襖", "pi2-ao3", -1.80),
        ("旅遊", "lv3-you2", -1.40),
        ("綠色", "lv4-se4", -1.45),
        ("女兒", "nv3-er2", -1.45),
        ("略微", "lve4-wei1", -1.65),
    ];

    for &(word, toned_str, sc) in CURATED_EDB_WORDS {
        let mut bases = Vec::new();
        let mut ok = true;
        for part in toned_str.split('-') {
            if let Some((b, Some(_))) = split_pinyin_syllable_ascii(part) {
                bases.push(b);
            } else {
                ok = false;
                break;
            }
        }
        if !ok {
            continue;
        }
        let p_key = format!("{PINYIN_KEY_PREFIX}{}", bases.join("-"));
        let pt_key = format!("{PINYIN_TONED_PREFIX}{toned_str}");
        insert_unigram_max(unigrams, &p_key, word, sc, 0.0);
        insert_unigram_max(unigrams, &pt_key, word, sc, 0.0);
        py_word_count += 1;
        py_toned_word_count += 1;
    }

    println!(
        "[KeyKeyDbCooker] EDB HanyuPinyin cooked (unihan={unihan_loaded}): hk_glyphs={}, chars={py_char_count}, rev={py_rev_count}, words={py_word_count}, toned_words={py_toned_word_count}",
        hk_glyphs.len()
    );
    Ok(())
}

fn run() -> Result<(), String> {
    let args = parse_args()?;
    if let Some(parent) = args.output_db.parent() {
        if !parent.as_os_str().is_empty() {
            fs::create_dir_all(parent).map_err(|e| format!("create output dir: {e}"))?;
        }
    }

    let db_path_str = args
        .output_db
        .to_str()
        .ok_or("non-UTF-8 output_db path")?;
    let db = SqliteDb::open_readwrite_create(db_path_str)?;
    db.execute("PRAGMA page_size = 8192")?;
    db.execute("PRAGMA synchronous = OFF")?;
    db.execute("PRAGMA journal_mode = MEMORY")?;

    let mut unigrams: BTreeMap<String, BTreeMap<String, (f32, f32)>> = BTreeMap::new();
    let mut bigrams: BTreeMap<(String, String, String), (String, f32)> = BTreeMap::new();

    if let Some(ref mc_dir) = args.mcbopomofo_dir {
        merge_mcbopomofo_corpus(mc_dir, &mut unigrams, &mut bigrams)?;
    }
    if let Some(ref of_tsv) = args.openformosa_bigrams {
        merge_openformosa_bigrams(of_tsv, &mut bigrams)?;
    }

    seed_offline_fallback_if_needed(args.openvanilla_dir.as_deref(), &mut unigrams, &mut bigrams)?;

    // Import BPMF + punctuations (MIT OpenVanilla or pure-Rust offline fallback)
    let (bpmf_cin, bpmf_fwd, bpmf_rev) =
        load_bpmf_tables_and_punctuations(args.openvanilla_dir.as_deref(), &mut unigrams)?;

    // 2026 Traditional Chinese Corpus Calibration (100% MIT / CC0-1.0 / Apache-2.0)
    apply_archaic_variant_guard(&mut unigrams, false);
    apply_combinatorial_fragment_cap(&mut unigrams);
    seed_curated_mandarin_phrases(&mut unigrams);
    seed_homophone_bigrams(&unigrams, &bpmf_rev, &mut bigrams);
    calibrate_and_prune_bigrams(&unigrams, &mut bigrams);

    // Import system .cin tables (MIT OpenVanilla Cangjie 3 & Quick 3 + pure-Rust MIT auxiliary tables)
    let mut system_cins = Vec::new();
    let mut system_cin_val_idx = Vec::new();
    let cj3_table = parse_and_clean_cangjie3_cin(args.openvanilla_dir.as_deref())?;
    let quick3_table = parse_and_clean_quick3_cin(args.openvanilla_dir.as_deref(), &cj3_table)?;
    system_cins.push(cj3_table);
    system_cin_val_idx.push(true);
    system_cins.push(quick3_table);
    system_cin_val_idx.push(false);
    system_cins.push(build_halfwidth_punctuations_cin());
    system_cin_val_idx.push(false);
    system_cins.push(build_mixedwidth_punctuations_cin());
    system_cin_val_idx.push(false);
    system_cins.push(build_bopomofo_correction_cin());
    system_cin_val_idx.push(false);

    // Cook license-cleared Cantonese lexicon & HK built-in `.cin` tables strictly AFTER
    // Mandarin calibration passes so Mandarin Golden TC scoring stays 100% invariant.
    let (hk_tables, spoken_word_hits) = cook_cantonese_and_hk_tables(
        args.cantonese_dir.as_deref(),
        &system_cins[0],
        &system_cins[1],
        &mut unigrams,
        &mut bigrams,
    )?;
    for (tbl, val_idx) in hk_tables {
        system_cins.push(tbl);
        system_cin_val_idx.push(val_idx);
    }
    system_cins.push(build_relaxhk_cin()?);
    system_cin_val_idx.push(true);
    system_cins.push(build_newyale_cin()?);
    system_cin_val_idx.push(true);
    // Enforce the archaic-variant guard across Cantonese `@C:` / `@CT:` buckets too so
    // `爲`/`僞`/`衆`/`喫`/`个` never outrank standard HK forms (`為`/`偽`/`眾`/`吃`/`個`).
    apply_archaic_variant_guard(&mut unigrams, true);

    // OpenCC tw2s maps
    let (tc2sc_stage0, tc2sc_stage1) = load_tc2sc_maps(args.opencc_dir.as_deref());

    // Associated phrases
    let assoc = build_associated_phrases(&unigrams);

    // Scheme-native Cantonese phonological initial-abbreviation anchor index (`@CI:`).
    // Built strictly AFTER `apply_archaic_variant_guard` and `build_associated_phrases` so
    // it inherits modern HK character forms without affecting `associated_phrases` or Mandarin.
    build_cantonese_anchor_index(&mut unigrams, &spoken_word_hits);

    // Shared OpenCC S->T->HK + EDB glyph normalization maps (single canonical owner).
    let opencc_hk = load_opencc_hk_maps(args.opencc_dir.as_deref());

    // Standalone HK EDB-compliant orthodox Hanyu Pinyin corpus (`@P:`, `@PT:`, `@PR:`).
    // Built strictly AFTER Mandarin, Cantonese, Associated Phrases, and `@CI:` passes so
    // all existing input methods remain 100% invariant.
    build_edb_hanyu_pinyin_corpus(
        args.unihan_dir.as_deref(),
        args.mcbopomofo_dir.as_deref(),
        args.opencc_dir.as_deref(),
        &opencc_hk,
        args.cantonese_dir.as_deref(),
        &mut unigrams,
    )?;

    // Clean-room MIT + Unicode CLDR + WordNet OMW Hong Kong English -> Cantonese/TC index (`@E:`).
    // Built strictly AFTER all existing IME tables so prior namespaces remain 100% invariant.
    build_english_to_hk_lexicon(
        args.unihan_dir.as_deref(),
        args.english_dir.as_deref(),
        &opencc_hk,
        &mut unigrams,
    )?;

    // Synthesize pure-MIT trilingual Unicode Symbol Picker categories (17 built-in + User Defined = 18)
    let canned_messages_xml = build_mit_canned_messages_xml();

    // -----------------------------------------------------------------------
    // 1. Write complete KeyKey.db via winsqlite3
    // -----------------------------------------------------------------------
    println!("[KeyKeyDbCooker] Writing KeyKey.db tables via winsqlite3...");
    db.execute("DROP TABLE IF EXISTS unigrams")?;
    db.execute("CREATE TABLE unigrams (qstring TEXT, current TEXT, probability REAL, backoff REAL)")?;
    db.execute("BEGIN")?;
    {
        let mut ins = db.prepare(
            "INSERT INTO unigrams (qstring, current, probability, backoff) VALUES (?, ?, ?, ?)",
        )?;
        for (q, vals) in &unigrams {
            for (cur, &(prob, back)) in vals {
                ins.reset();
                ins.bind_text(1, q)?;
                ins.bind_text(2, cur)?;
                ins.bind_f64(3, prob as f64)?;
                ins.bind_f64(4, back as f64)?;
                ins.step()?;
            }
        }
    }
    db.execute("COMMIT")?;
    db.execute("CREATE INDEX unigrams_index ON unigrams (qstring)")?;

    db.execute("DROP TABLE IF EXISTS bigrams")?;
    db.execute("CREATE TABLE bigrams (qstring TEXT, previous TEXT, current TEXT, probability REAL)")?;
    db.execute("BEGIN")?;
    {
        let mut ins = db.prepare(
            "INSERT INTO bigrams (qstring, previous, current, probability) VALUES (?, ?, ?, ?)",
        )?;
        for ((prev, _cq, curr), (full_q, prob)) in &bigrams {
            ins.reset();
            ins.bind_text(1, full_q)?;
            ins.bind_text(2, prev)?;
            ins.bind_text(3, curr)?;
            ins.bind_f64(4, *prob as f64)?;
            ins.step()?;
        }
    }
    db.execute("COMMIT")?;
    db.execute("CREATE INDEX bigrams_index ON bigrams (qstring)")?;

    write_cin_table_to_sqlite(&db, &bpmf_cin, true)?;
    for (cin, &val_idx) in system_cins.iter().zip(system_cin_val_idx.iter()) {
        write_cin_table_to_sqlite(&db, cin, val_idx)?;
    }

    db.execute("DROP TABLE IF EXISTS associated_phrases")?;
    db.execute("CREATE TABLE associated_phrases (headchar TEXT, data TEXT)")?;
    db.execute("BEGIN")?;
    {
        let mut ins = db.prepare("INSERT INTO associated_phrases (headchar, data) VALUES (?, ?)")?;
        for (h, d) in &assoc {
            ins.reset();
            ins.bind_text(1, h)?;
            ins.bind_text(2, d)?;
            ins.step()?;
        }
    }
    db.execute("COMMIT")?;
    db.execute("CREATE INDEX associated_phrases_index ON associated_phrases (headchar)")?;

    db.execute("DROP TABLE IF EXISTS tc2sc_map")?;
    db.execute("CREATE TABLE tc2sc_map (stage INTEGER, src TEXT, dst TEXT)")?;
    db.execute("BEGIN")?;
    {
        let mut ins = db.prepare("INSERT INTO tc2sc_map (stage, src, dst) VALUES (?, ?, ?)")?;
        for (stage, map) in [(0i64, &tc2sc_stage0), (1i64, &tc2sc_stage1)] {
            for (s, d) in map {
                ins.reset();
                ins.bind_i64(1, stage)?;
                ins.bind_text(2, s)?;
                ins.bind_text(3, d)?;
                ins.step()?;
            }
        }
    }
    db.execute("COMMIT")?;

    let now_ts = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
        .to_string();
    db.execute("DROP TABLE IF EXISTS prepopulated_service_data")?;
    db.execute("CREATE TABLE prepopulated_service_data (key TEXT, value TEXT)")?;
    db.execute("BEGIN")?;
    {
        let mut ins =
            db.prepare("INSERT INTO prepopulated_service_data (key, value) VALUES (?, ?)")?;
        ins.bind_text(1, "canned_messages")?;
        ins.bind_text(2, &canned_messages_xml)?;
        ins.step()?;
        ins.reset();
        ins.bind_text(1, "canned_messages_timestamp")?;
        ins.bind_text(2, &now_ts)?;
        ins.step()?;
    }
    db.execute("COMMIT")?;
    db.execute(
        "CREATE INDEX prepopulated_service_data_index ON prepopulated_service_data (key)",
    )?;

    db.execute("DROP TABLE IF EXISTS cooked_information")?;
    db.execute("CREATE TABLE cooked_information (key TEXT, value TEXT)")?;
    {
        let mut ins = db.prepare("INSERT INTO cooked_information (key, value) VALUES (?, ?)")?;
        ins.bind_text(1, "version")?;
        ins.bind_text(2, &args.version)?;
        ins.step()?;
    }

    db.execute("ANALYZE")?;
    db.execute("VACUUM")?;

    let required_tables = [
        "unigrams",
        "bigrams",
        "associated_phrases",
        "Mandarin-bpmf-cin",
        "Generic-Relaxhk-cin",
        "Generic-NewYale-cin",
        "Generic-cj-cin",
        "Generic-simplex-cin",
        "Generic-cj5-hk-cin",
        "Generic-simplex5-hk-cin",
        "Generic-stroke5-cin",
        "Punctuations-cj-halfwidth-cin",
        "Punctuations-cj-mixedwidth-cin",
        "BopomofoCorrection-bopomofo-correction-cin",
        "tc2sc_map",
        "prepopulated_service_data",
        "cooked_information",
    ];
    for t in required_tables {
        let mut st = db.prepare(&format!("SELECT COUNT(*) FROM \"{t}\""))?;
        let count = if st.step()? == StepResult::Row {
            st.col_i64(0)
        } else {
            -1
        };
        println!("  table {t}: {count} rows");
        if count <= 0 {
            return Err(format!("table {t} is empty after cooking"));
        }
    }
    drop(db);

    // -----------------------------------------------------------------------
    // 2. Build & verify zero-copy memory-mapped binary KeyKeyLexicon.klm
    // -----------------------------------------------------------------------
    let klm_unigrams: BTreeMap<String, Vec<(String, f32, f32)>> = unigrams
        .into_iter()
        .map(|(q, m)| {
            let v = m.into_iter().map(|(c, (p, b))| (c, p, b)).collect();
            (q, v)
        })
        .collect();
    let klm_bigrams: Vec<(String, String, String, f32)> = bigrams
        .into_iter()
        .map(|((prev, cq, curr), (_, p))| (prev, cq, curr, p))
        .collect();

    let klm_bytes = write_klm_file(
        &args.klm_out,
        &KlmBuildInput {
            version: args.version.clone(),
            unigrams: klm_unigrams,
            bigrams: klm_bigrams,
            bpmf_fwd,
            bpmf_rev,
            assoc,
            tc2sc_stage0,
            tc2sc_stage1,
            system_cins,
            canned_messages_xml,
        },
    )?;

    // Self-verify KLM mmap header, full FNV-1a checksum, and counts
    let verify_store = LexiconStore::open_mmap(&args.klm_out)?;
    verify_store.verify_full_checksum()?;
    println!(
        "[KeyKeyDbCooker] Wrote & verified {} ({klm_bytes} bytes, unigrams={}, bigrams={}, version={})",
        args.klm_out.display(),
        verify_store.unigram_count(),
        verify_store.bigram_count(),
        verify_store.version()
    );
    Ok(())
}

fn strip_parenthetical_glosses(raw: &str) -> String {
    let mut out = String::with_capacity(raw.len());
    let mut depth = 0usize;
    for ch in raw.chars() {
        match ch {
            '(' | '[' => depth += 1,
            ')' | ']' => depth = depth.saturating_sub(1),
            _ if depth == 0 => out.push(ch),
            _ => {}
        }
    }
    out
}

fn is_english_gloss_stopword(w: &str) -> bool {
    matches!(
        w,
        "a" | "an"
            | "the"
            | "of"
            | "in"
            | "on"
            | "at"
            | "by"
            | "to"
            | "as"
            | "is"
            | "it"
            | "be"
            | "or"
            | "etc"
            | "one"
            | "used"
            | "same"
            | "form"
            | "kind"
            | "type"
            | "name"
    )
}

fn is_cantonese_collision_guard_en(w: &str) -> bool {
    matches!(
        w,
        "gam" | "lei"
            | "hoi"
            | "moi"
            | "tui"
            | "mou"
            | "tau"
            | "chi"
            | "phi"
            | "psi"
            | "eta"
            | "rho"
            | "ngo"
            | "hai"
            | "nei"
            | "sai"
            | "tai"
            | "wai"
            | "zai"
            | "tlw"
            | "hqi"
            | "rrr"
    )
}

fn build_english_to_hk_lexicon(
    unihan_dir: Option<&Path>,
    english_dir: Option<&Path>,
    opencc_hk: &OpenCcHkMaps,
    unigrams: &mut BTreeMap<String, BTreeMap<String, (f32, f32)>>,
) -> Result<(), String> {
    let mut curated_groups = 0usize;
    let mut curated_rows = 0usize;
    let mut curated_keys: HashSet<String> = HashSet::new();

    // Tier 1: Authoritative clean-room MIT Hong Kong English -> Cantonese & Traditional Chinese table.
    // Scored strictly highest (-1.10..-2.50) so everyday HK phrasing always leads.
    for &(raw_en, cands) in english_lexicon::curated_english_to_hk_entries() {
        let key_en = raw_en.trim().to_ascii_lowercase();
        if key_en.is_empty() || !key_en.bytes().all(|b| b.is_ascii_lowercase()) {
            continue;
        }
        let q = format!("{ENGLISH_KEY_PREFIX}{key_en}");
        let bucket = unigrams.entry(q).or_default();
        if curated_keys.insert(key_en) {
            curated_groups += 1;
        }
        for (idx, &cand) in cands.iter().enumerate() {
            if cand.is_empty() {
                continue;
            }
            let prob = (-1.10f32 - (idx as f32) * 0.09f32).max(-2.50f32);
            let entry = bucket.entry(cand.to_string()).or_insert((prob, 0.0));
            if prob > entry.0 {
                entry.0 = prob;
            }
            curated_rows += 1;
        }
    }

    // Collect finalized corpus probabilities ONCE for OMW attestation & Unihan noise floor,
    // retaining raw keys and storing HK-variant-normalized aliases (`opencc_hk.convert_hk_variants`)
    // via max-score merge so Taiwan-variant corpus unigrams (`衛生`/`麵包`/`裡面`) attest HK-normalized OMW/Unihan hits.
    let mut word_prob: HashMap<String, f32> = HashMap::with_capacity(240_000);
    let mut canto_prob: HashMap<String, f32> = HashMap::with_capacity(180_000);
    let mut common_char_prob: HashMap<char, f32> = HashMap::new();
    let merge_word_max = |map: &mut HashMap<String, f32>, key: &str, p: f32| {
        if let Some(slot) = map.get_mut(key) {
            if p > *slot {
                *slot = p;
            }
        } else {
            map.insert(key.to_string(), p);
        }
    };
    let merge_char_max = |map: &mut HashMap<char, f32>, ch: char, p: f32| {
        map.entry(ch)
            .and_modify(|e| {
                if p > *e {
                    *e = p;
                }
            })
            .or_insert(p);
    };
    for (q, vals) in unigrams.iter() {
        let is_canto = q.starts_with(CANTONESE_KEY_PREFIX) && !q.starts_with("@C:@ny:");
        let is_mand = !is_special_lexicon_key(q);
        if !is_canto && !is_mand {
            continue;
        }
        for (cur, &(p, _)) in vals {
            let clen = cur.chars().count();
            if (1..=4).contains(&clen) && cur.chars().all(is_cjk_char) {
                merge_word_max(&mut word_prob, cur, p);
                let hk_conv = opencc_hk.convert_hk_variants(cur);
                let hk_alias = if hk_conv != *cur {
                    let norm = normalize_nfc(&hk_conv);
                    merge_word_max(&mut word_prob, &norm, p);
                    Some(norm)
                } else {
                    None
                };
                if is_canto {
                    merge_word_max(&mut canto_prob, cur, p);
                    if let Some(ref alias) = hk_alias {
                        merge_word_max(&mut canto_prob, alias, p);
                    }
                    if clen == 1 && p >= -5.60 {
                        if let Some(ch) = cur.chars().next() {
                            if (0x4E00..=0x9FFF).contains(&(ch as u32)) {
                                merge_char_max(&mut common_char_prob, ch, p);
                                if let Some(&hk_ch) = opencc_hk.hk_var_chars.get(&ch) {
                                    if (0x4E00..=0x9FFF).contains(&(hk_ch as u32)) {
                                        merge_char_max(&mut common_char_prob, hk_ch, p);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Tier 2 (Unicode CLDR yue/zh_Hant_HK, -2.55..-2.68) & Tier 3 (corpus-attested OMW CWN+COW, -2.95..-3.90).
    let mut cldr_cands: BTreeMap<String, Vec<(String, f32)>> = BTreeMap::new();
    let mut omw_scored: BTreeMap<String, HashMap<String, f32>> = BTreeMap::new();
    if let Some(edir) = english_dir {
        let tsv_path = edir.join("omw_cldr_en_hk.tsv");
        if tsv_path.is_file() {
            let text = fs::read_to_string(&tsv_path)
                .map_err(|e| format!("read omw_cldr_en_hk.tsv: {e}"))?;
            for raw in text.lines() {
                let line = raw.trim_start_matches('\u{FEFF}').trim();
                if line.is_empty() {
                    continue;
                }
                let cols: Vec<&str> = line.split('\t').collect();
                if cols.len() < 6 {
                    continue;
                }
                let en_word = cols[0].trim();
                if en_word.len() < 3
                    || en_word.len() > 20
                    || !en_word.bytes().all(|b| b.is_ascii_lowercase())
                    || is_cantonese_collision_guard_en(en_word)
                {
                    continue;
                }
                let src_tag = cols[1].trim();
                let pos = cols[2].trim();
                let en_rank: usize = cols[3].trim().parse().unwrap_or(9);
                let zh_rank: usize = cols[4].trim().parse().unwrap_or(9);
                let raw_zh = cols[5].trim();
                if raw_zh.is_empty() {
                    continue;
                }

                match src_tag {
                    "cldr_yue" | "cldr_hk" => {
                        let zh = normalize_nfc(&opencc_hk.convert_hk_variants(raw_zh));
                        let clen = zh.chars().count();
                        if !(1..=4).contains(&clen)
                            || !zh.chars().all(is_cjk_char)
                            || contains_legacy_brand(&zh)
                            || is_private_use_tofu(&zh)
                        {
                            continue;
                        }
                        let sc = if src_tag == "cldr_yue" { -2.55f32 } else { -2.68f32 };
                        cldr_cands.entry(en_word.to_string()).or_default().push((zh, sc));
                    }
                    "omw_cwn" | "omw_cow" => {
                        let converted = if src_tag == "omw_cwn" {
                            opencc_hk.convert_hk_variants(raw_zh)
                        } else {
                            opencc_hk.convert_s2hk(raw_zh)
                        };
                        let zh = normalize_nfc(&converted);
                        let clen = zh.chars().count();
                        if !(1..=4).contains(&clen)
                            || !zh.chars().all(is_cjk_char)
                            || contains_legacy_brand(&zh)
                            || is_private_use_tofu(&zh)
                        {
                            continue;
                        }
                        let Some(&wp) = word_prob.get(&zh) else {
                            continue;
                        };
                        let base = canto_prob.get(&zh).map(|&cp| cp + 0.35).unwrap_or(wp);
                        let pos_bonus = match pos {
                            "n" => 0.65f32,
                            "a" | "s" | "r" => 0.35f32,
                            _ => 0.0f32,
                        };
                        let en_primary_bonus = match en_rank {
                            0 => 0.30f32,
                            1 => 0.10f32,
                            _ => 0.0f32,
                        };
                        let src_bonus = if src_tag == "omw_cwn" { 0.30f32 } else { 0.0f32 };
                        let len_adj = match clen {
                            2 => 0.35f32,
                            3 => 0.15f32,
                            1 => -0.15f32,
                            _ => -0.10f32,
                        };
                        let zh_rank_bonus = if zh_rank == 0 { 0.15f32 } else { 0.0f32 };
                        let raw_sc =
                            base + pos_bonus + en_primary_bonus + src_bonus + len_adj + zh_rank_bonus;
                        let entry = omw_scored.entry(en_word.to_string()).or_default();
                        entry
                            .entry(zh)
                            .and_modify(|prev| {
                                if raw_sc > *prev {
                                    *prev = raw_sc;
                                }
                            })
                            .or_insert(raw_sc);
                    }
                    _ => {}
                }
            }
        }
    }

    let mut cldr_new_groups = 0usize;
    let mut cldr_rows = 0usize;
    for (en_word, mut items) in cldr_cands {
        items.sort_by(|a, b| {
            b.1.partial_cmp(&a.1)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| a.0.cmp(&b.0))
        });
        let q = format!("{ENGLISH_KEY_PREFIX}{en_word}");
        let is_new = !unigrams.contains_key(&q);
        let bucket = unigrams.entry(q).or_default();
        let mut added = 0usize;
        for (zh, sc) in items {
            if added >= 4 {
                break;
            }
            if !bucket.contains_key(&zh) {
                bucket.insert(zh, (sc, 0.0));
                added += 1;
                cldr_rows += 1;
            }
        }
        if is_new && added > 0 {
            cldr_new_groups += 1;
        }
    }

    let mut omw_new_groups = 0usize;
    let mut omw_rows = 0usize;
    for (en_word, score_map) in omw_scored {
        let mut items: Vec<(String, f32)> = score_map.into_iter().collect();
        items.sort_by(|a, b| {
            b.1.partial_cmp(&a.1)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| a.0.cmp(&b.0))
        });
        let q = format!("{ENGLISH_KEY_PREFIX}{en_word}");
        let is_new = !unigrams.contains_key(&q);
        let bucket = unigrams.entry(q).or_default();
        let mut added = 0usize;
        for (rank, (zh, raw_sc)) in items.into_iter().take(5).enumerate() {
            if bucket.contains_key(&zh) {
                continue;
            }
            let base_tier3 = (-2.95f32 + ((raw_sc + 1.5f32).clamp(-4.0f32, 0.0f32) * 0.15f32))
                .clamp(-3.55f32, -2.95f32);
            let sc = (base_tier3 - (rank as f32) * 0.08f32).max(-3.90f32);
            bucket.insert(zh, (sc, 0.0));
            added += 1;
            omw_rows += 1;
        }
        if is_new && added > 0 {
            omw_new_groups += 1;
        }
    }

    // Tier 4: Strictly filtered Unihan_Readings.txt `kDefinition` (Unicode-3.0, already pinned),
    // normalized to Hong Kong standard glyphs via shared `opencc_hk` (`Apache-2.0`).
    // Scored strictly below Tier 3 OMW (`-4.35..-5.98`) as single-char fallback.
    let mut unihan_cands: HashMap<String, Vec<(String, f32)>> = HashMap::new();
    if let Some(udir) = unihan_dir {
        let readings_path = udir.join("Unihan_Readings.txt");
        if readings_path.is_file() {
            let text = fs::read_to_string(&readings_path)
                .map_err(|e| format!("read Unihan_Readings.txt for @E: {e}"))?;
            for line in text.lines() {
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let mut cols = line.split('\t');
                let (Some(cp_s), Some(field), Some(val)) = (cols.next(), cols.next(), cols.next())
                else {
                    continue;
                };
                if field != "kDefinition" {
                    continue;
                }
                let Some(raw_ch) = parse_unihan_codepoint(cp_s) else {
                    continue;
                };
                let hk_ch = opencc_hk.hk_var_chars.get(&raw_ch).copied().unwrap_or(raw_ch);
                let Some(&c_prob) = common_char_prob
                    .get(&hk_ch)
                    .or_else(|| common_char_prob.get(&raw_ch))
                else {
                    continue;
                };
                let cleaned = strip_parenthetical_glosses(val);
                let mut seen_words: HashSet<String> = HashSet::new();
                for (clause_idx, raw_clause) in cleaned.split(&[';', ','][..]).enumerate() {
                    let lc = raw_clause.trim().to_ascii_lowercase();
                    if lc.is_empty() {
                        continue;
                    }
                    if lc.contains("sound of")
                        || lc.contains("used in")
                        || lc.contains("surname")
                        || lc.contains("name of")
                        || lc.contains("county in")
                        || lc.contains("river in")
                        || lc.contains("mountain in")
                        || lc.contains("state in")
                        || lc.contains("ancient")
                        || lc.contains("archaic")
                        || lc.contains("variant")
                        || lc.contains("radical")
                        || lc.contains("dialect")
                        || lc.contains("classical")
                        || lc.contains("dynasty")
                        || lc.contains("see u+")
                    {
                        continue;
                    }
                    let stripped = lc
                        .strip_prefix("to ")
                        .or_else(|| lc.strip_prefix("a "))
                        .or_else(|| lc.strip_prefix("an "))
                        .or_else(|| lc.strip_prefix("the "))
                        .unwrap_or(&lc)
                        .trim();
                    if stripped.len() < 2
                        || stripped.len() > 20
                        || !stripped.bytes().all(|b| b.is_ascii_lowercase())
                        || is_english_gloss_stopword(stripped)
                        || is_cantonese_collision_guard_en(stripped)
                    {
                        continue;
                    }
                    if !seen_words.insert(stripped.to_string()) {
                        continue;
                    }
                    let score = -4.10f32
                        + (c_prob.clamp(-5.60, -1.00) * 0.25f32)
                        - ((clause_idx.min(4) as f32) * 0.12f32);
                    unihan_cands
                        .entry(stripped.to_string())
                        .or_default()
                        .push((hk_ch.to_string(), score));
                }
            }
        }
    }

    let mut unihan_groups = 0usize;
    let mut unihan_rows = 0usize;
    for (en_word, mut items) in unihan_cands {
        items.sort_by(|a, b| {
            b.1.partial_cmp(&a.1)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| a.0.cmp(&b.0))
        });
        let q = format!("{ENGLISH_KEY_PREFIX}{en_word}");
        let is_new_group = !unigrams.contains_key(&q);
        let bucket = unigrams.entry(q).or_default();
        if bucket.len() >= 8 {
            continue;
        }
        let max_add = 12usize.saturating_sub(bucket.len());
        let mut added = 0usize;
        for (ch_str, score) in items {
            if added >= max_add {
                break;
            }
            if !bucket.contains_key(&ch_str) {
                bucket.insert(ch_str, (score, 0.0));
                added += 1;
                unihan_rows += 1;
            }
        }
        if is_new_group && added > 0 {
            unihan_groups += 1;
        }
    }

    println!(
        "[KeyKeyDbCooker] Built HK English->Cantonese/TC index (@E:): tier1_curated={} ({} rows), tier2_cldr_new={} ({} rows), tier3_omw_new={} ({} rows), tier4_unihan_new={} ({} rows), total_keys={}",
        curated_groups,
        curated_rows,
        cldr_new_groups,
        cldr_rows,
        omw_new_groups,
        omw_rows,
        unihan_groups,
        unihan_rows,
        curated_groups + cldr_new_groups + omw_new_groups + unihan_groups
    );
    Ok(())
}

fn main() {
    if let Err(err) = run() {
        eprintln!("[KeyKeyDbCooker] ERROR: {err}");
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_v116_hkcancor_academic_normalization_and_reading_aware_gaa_ge() {
        assert_eq!(normalize_hkcancor_academic_word("噉樣", Some(&["gam", "joeng"])), "咁樣");
        assert_eq!(normalize_hkcancor_academic_word("係𡃉", Some(&["hai", "gaa"])), "係㗎");
        assert_eq!(normalize_hkcancor_academic_word("佢𡃉", Some(&["keoi", "ge"])), "佢嘅");
        assert_eq!(normalize_hkcancor_academic_word("𡃉", None), "嘅");
        assert_eq!(normalize_hkcancor_academic_word("係𠻺嚹囖吖", None), "係呀啦囉呀");
        assert_eq!(normalize_hkcancor_academic_word("爲僞衆喫个", None), "為偽眾吃個");
        // Modern Hong Kong Cantonese particles remain untouched.
        assert_eq!(
            normalize_hkcancor_academic_word("呢嘅咗喺啲嚟唔冇佢係乜嘢", None),
            "呢嘅咗喺啲嚟唔冇佢係乜嘢"
        );
    }

    #[test]
    fn test_v116_spoken_canto_bigram_calibration_bounds_and_phrase_safety() {
        let mut unigrams: BTreeMap<String, BTreeMap<String, (f32, f32)>> = BTreeMap::new();
        unigrams
            .entry("@C:zi".to_string())
            .or_default()
            .extend([
                ("知".to_string(), (-2.30, -0.30)),
                ("之".to_string(), (-2.10, -0.30)),
                ("子".to_string(), (-2.40, -0.30)),
            ]);
        let mut hk_raw = HashMap::new();
        hk_raw.insert(("唔".to_string(), "@C:zi".to_string(), "知".to_string()), 40);
        hk_raw.insert(("唔".to_string(), "@C:zi".to_string(), "之".to_string()), 3);
        hk_raw.insert(("唔".to_string(), "@C:zi".to_string(), "子".to_string()), 2);
        // Below noise floor (cnt=1) must be dropped.
        hk_raw.insert(("佢".to_string(), "@C:zi".to_string(), "知".to_string()), 1);

        let calibrated = calibrate_spoken_canto_bigrams(&hk_raw, &HashMap::new(), &unigrams, 25_000);
        // At most top-2 per (prev, curr_q) -> `知` (rank 0) and `之` (rank 1); `子` (rank 2) pruned.
        assert_eq!(calibrated.len(), 2);
        assert_eq!(calibrated[0].2, "知");
        assert_eq!(calibrated[1].2, "之");
        // Anchored above backoff (-2.30 - 0.30 = -2.60) and bounded inside [-4.80, -0.55].
        let bi_zi = calibrated[0].3;
        assert!(bi_zi > -2.30 && bi_zi <= -0.55 && bi_zi >= -4.80, "unexpected bi_zi={bi_zi}");
        // Phrase safety: `P(唔=-2.28) + bi_zi - 0.60 < P(唔知=-2.15) + 0.05`
        assert!(-2.28 + bi_zi - 0.60 < -2.15 + 0.05);

        // Weaker attested phrase safety (`佢話` at -5.50 vs `佢`=-2.25, `華`=-2.60, `話`=-2.75):
        // cap = -5.50 - (-2.25) + 0.60 = -2.65 (> backoff_floor -3.05), so `bi` clamps to `-2.65`.
        unigrams.entry("@C:keoi".to_string()).or_default().insert("佢".to_string(), (-2.25, -0.30));
        unigrams.entry("@C:waa".to_string()).or_default().extend([
            ("華".to_string(), (-2.60, -0.30)),
            ("話".to_string(), (-2.75, -0.30)),
        ]);
        unigrams
            .entry("@C:keoi-waa".to_string())
            .or_default()
            .insert("佢話".to_string(), (-5.50, -0.25));
        // Very weak phrase where `cap <= backoff_floor` (`-6.20 - (-2.25) + 0.60 = -3.35 <= -3.05`) -> skipped.
        unigrams.entry("@C:taa".to_string()).or_default().insert("他".to_string(), (-2.25, -0.30));
        unigrams
            .entry("@C:taa-waa".to_string())
            .or_default()
            .insert("他話".to_string(), (-6.20, -0.25));
        // Multi-char prev (`backoff = -0.25`) at exact backoff boundary (`-5.60 - (-2.00) + 0.60 = -3.00 <= -2.75 - 0.25`) -> skipped.
        unigrams
            .entry("@C:ngo-dei".to_string())
            .or_default()
            .insert("我哋".to_string(), (-2.00, -0.25));
        unigrams
            .entry("@C:ngo-dei-waa".to_string())
            .or_default()
            .insert("我哋話".to_string(), (-5.60, -0.25));
        // Sub-floor phrase (`cap = -8.00 - (-2.25) + 0.60 = -5.15 < -4.80`) -> skipped (never floored back up).
        unigrams.entry("@C:nei".to_string()).or_default().insert("你".to_string(), (-2.25, -0.30));
        unigrams
            .entry("@C:nei-waa".to_string())
            .or_default()
            .insert("你話".to_string(), (-8.00, -0.25));

        let mut weak_raw = HashMap::new();
        weak_raw.insert(("佢".to_string(), "@C:waa".to_string(), "話".to_string()), 2);
        weak_raw.insert(("他".to_string(), "@C:waa".to_string(), "話".to_string()), 20);
        weak_raw.insert(("我哋".to_string(), "@C:waa".to_string(), "話".to_string()), 20);
        weak_raw.insert(("你".to_string(), "@C:waa".to_string(), "話".to_string()), 20);
        let weak_cal = calibrate_spoken_canto_bigrams(&weak_raw, &HashMap::new(), &unigrams, 25_000);
        assert_eq!(weak_cal.len(), 1, "very-weak/multi-char-backoff/sub-floor phrases must be skipped: {weak_cal:?}");
        assert_eq!(weak_cal[0].0, "佢");
        assert!(
            (weak_cal[0].3 - (-2.65)).abs() < 1e-4,
            "weaker phrase `佢話` (-5.50) must clamp spoken bigram to -2.65, got {}",
            weak_cal[0].3
        );
    }

    #[test]
    fn test_v116_opencc_s2hk_edb_overrides_and_english_four_tier_order() {
        let mut maps = load_opencc_hk_maps(None);
        maps.st_phrases.insert("软件".to_string(), "軟件".to_string());
        maps.st_phrases.insert("面包".to_string(), "麵包".to_string());
        maps.st_phrases.insert("卫生".to_string(), "衛生".to_string());
        maps.st_phrases.insert("里面".to_string(), "裡面".to_string());
        maps.max_st_phrase_len = 2;
        maps.st_chars.insert('线', '線');
        assert_eq!(maps.convert_s2hk("软件"), "軟件");
        assert_eq!(maps.convert_s2hk("面包"), "麪包");
        assert_eq!(maps.convert_s2hk("卫生"), "衞生");
        assert_eq!(maps.convert_s2hk("里面"), "裏面");
        assert_eq!(maps.convert_s2hk("线"), "線");
        assert_eq!(maps.convert_hk_variants("綫裡衛麵"), "線裏衞麪");

        // Build 4-tier @E: in a temp dir and verify strict Tier 1 > Tier 2 > Tier 3 > Tier 4 priority + collision guard.
        let root = std::env::temp_dir().join(format!("keykey_cooker_v116_{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        fs::write(
            root.join("omw_cldr_en_hk.tsv"),
            "gas\tcldr_yue\tn\t0\t0\t氣\n\
             gas\tomw_cow\tn\t0\t0\t气\n\
             telescope\tcldr_yue\tn\t0\t0\t望遠鏡\n\
             telescope\tomw_cwn\tn\t0\t0\t千里眼\n\
             algorithm\tomw_cow\tn\t0\t0\t算法\n\
             sanitation\tomw_cwn\tn\t0\t0\t衛生\n\
             bakery\tomw_cow\tn\t0\t0\t面包\n\
             interior\tomw_cwn\tn\t0\t0\t裡面\n\
             gam\tomw_cwn\tn\t0\t0\t魚群\n",
        )
        .unwrap();
        fs::write(
            root.join("Unihan_Readings.txt"),
            "U+6C23\tkDefinition\tair, gas, steam\nU+7B97\tkDefinition\talgorithm\nU+885E\tkDefinition\tguardpost\n",
        )
        .unwrap();
        let mut unigrams: BTreeMap<String, BTreeMap<String, (f32, f32)>> = BTreeMap::new();
        for (q, w, p) in [
            ("@C:mong-jyun-geng", "望遠鏡", -3.0),
            ("@C:cin-lei-ngaan", "千里眼", -4.2),
            ("@C:syun-faat", "算法", -3.2),
            ("@C:jyu-kwan", "魚群", -3.5),
            ("@C:hei", "氣", -2.5),
            ("@C:syun", "算", -2.8),
            // Taiwan-variant corpus unigrams only (`衛生`, `麵包`, `裡面`, `衛`): HK-variant aliasing must attest HK OMW/Unihan forms.
            ("wei-sheng", "衛生", -2.6),
            ("mian-bao", "麵包", -2.7),
            ("@C:leoi-min", "裡面", -2.9),
            ("@C:wai", "衛", -2.8),
        ] {
            unigrams.entry(q.to_string()).or_default().insert(w.to_string(), (p, 0.0));
        }
        build_english_to_hk_lexicon(Some(&root), Some(&root), &maps, &mut unigrams).unwrap();

        // Tier 1 (`gas -> 煤氣`) beats Tier 2 CLDR (`氣`).
        let gas_b = unigrams.get("@E:gas").expect("@E:gas");
        assert!(gas_b["煤氣"].0 > gas_b["氣"].0);
        // Tier 2 CLDR (`telescope -> 望遠鏡`) beats Tier 3 OMW (`千里眼`).
        let tele_b = unigrams.get("@E:telescope").expect("@E:telescope");
        assert!(tele_b["望遠鏡"].0 > tele_b["千里眼"].0);
        // Tier 3 OMW (`algorithm -> 算法`) beats Tier 4 Unihan (`算`).
        let algo_b = unigrams.get("@E:algorithm").expect("@E:algorithm");
        assert!(algo_b["算法"].0 > algo_b["算"].0);
        // HK-variant corpus aliasing attests `衞生`, `麪包`, `裏面`, and direct HK Unihan `U+885E` `衞`.
        assert!(unigrams.get("@E:sanitation").map_or(false, |b| b.contains_key("衞生")));
        assert!(unigrams.get("@E:bakery").map_or(false, |b| b.contains_key("麪包")));
        assert!(unigrams.get("@E:interior").map_or(false, |b| b.contains_key("裏面")));
        assert!(unigrams.get("@E:guardpost").map_or(false, |b| b.contains_key("衞")));
        // 3-letter Cantonese syllable guard blocks `gam` from OMW.
        assert!(!unigrams.contains_key("@E:gam"));

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn test_v116_cantonese_anchor_index_length_neutralized_floor_and_spoken_boost() {
        let mut unigrams: BTreeMap<String, BTreeMap<String, (f32, f32)>> = BTreeMap::new();
        // 2-char: `-5.40` (>= -5.55) kept; `-5.80` (< -5.55) dropped; `-6.50` with spoken hits>=2 promoted & kept.
        unigrams
            .entry("@C:sau-gung".to_string())
            .or_default()
            .extend([
                ("收工".to_string(), (-5.40, 0.0)),
                ("手功".to_string(), (-5.80, 0.0)),
                ("收宮".to_string(), (-6.50, 0.0)),
            ]);
        // 3-char (`eff_floor = -5.30`): `-5.09` kept; `-5.45` dropped.
        unigrams
            .entry("@C:zou-hei-je".to_string())
            .or_default()
            .extend([
                ("做起嘢".to_string(), (-5.09, 0.0)),
                ("做喜嘢".to_string(), (-5.45, 0.0)),
            ]);
        // 5-char (`eff_floor = -4.80`): obscure `-5.10` (would pass flat -5.55!) dropped by length neutralization.
        unigrams
            .entry("@C:daai-gaa-hou-aa-maa".to_string())
            .or_default()
            .insert("大家好呀嗎".to_string(), (-5.10, 0.0));
        // Top-K cap (`36`): insert 45 entries into `@CI:hh` and verify exactly 36 top-ranked survive.
        let hh_bucket = unigrams.entry("@C:hung-ham".to_string()).or_default();
        for idx in 0..45u32 {
            let ch = char::from_u32(0x4E00 + idx).unwrap();
            hh_bucket.insert(format!("紅{ch}"), (-2.00 - (idx as f32) * 0.05, 0.0));
        }

        let mut spoken_hits: HashMap<String, u32> = HashMap::new();
        spoken_hits.insert("收宮".to_string(), 3);
        build_cantonese_anchor_index(&mut unigrams, &spoken_hits);

        let sg = unigrams.get("@CI:sg").expect("@CI:sg bucket");
        assert!(sg.contains_key("收工\tsau-gung"), "2-char -5.40 >= -5.55 must stay");
        assert!(!sg.contains_key("手功\tsau-gung"), "2-char -5.80 < -5.55 must be pruned");
        assert!(
            sg.contains_key("收宮\tsau-gung"),
            "spoken_word_hits>=2 must boost ci_prob before floor check"
        );

        let zhj = unigrams.get("@CI:zhj").expect("@CI:zhj bucket");
        assert!(zhj.contains_key("做起嘢\tzou-hei-je"), "3-char -5.09 >= -5.30 must stay");
        assert!(!zhj.contains_key("做喜嘢\tzou-hei-je"), "3-char -5.45 < -5.30 must be pruned");

        assert!(
            !unigrams.contains_key("@CI:dgham"),
            "5-char -5.10 < -4.80 must be pruned by length-neutralized floor"
        );

        let hh = unigrams.get("@CI:hh").expect("@CI:hh bucket");
        assert_eq!(hh.len(), 36, "ANCHOR_TOP_K must cap @CI: bucket at 36 entries");
        assert!(hh.contains_key("紅一\thung-ham"), "highest-ranked entry must survive top-36 cap");
        let dropped_44 = format!("紅{}\thung-ham", char::from_u32(0x4E00 + 44).unwrap());
        assert!(!hh.contains_key(&dropped_44), "45th-ranked entry must be truncated");
    }
}
