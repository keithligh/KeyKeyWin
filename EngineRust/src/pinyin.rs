//! Pure-Rust Orthodox Hanyu Pinyin Engine (`HanyuPinyin` — `漢語拼音`).
//!
//! Aligned with Hong Kong Education Bureau (EDB) Primary IIT `IT-B2`
//! (`《小學資訊與創新科技課程框架（擬定稿）》`), `《漢語拼音方案》`,
//! `《普通話科課程指引（小一至中三）》`, `《普通話異讀詞審音表》`, and
//! `《常用字字形表》` / `《香港小學學習字詞表》`:
//! - Strict full-syllable `全拼` (single characters + `2..=4`-syllable dictionary vocabulary).
//! - Strict `ü -> v` orthography (`nv`, `lv`, `nve`, `lve` only; `ju/qu/xu/yu` use `u`;
//!   `nu`/`lu` never match `女`/`綠`; non-standard `jv/qv/xv/yv` rejected).
//! - Standard `隔音符號` `'` (`xi'an` 西安, `qi'e` 企鵝, `pi'ao` 皮襖).
//! - Zero `簡拼` (`nh`), zero fuzzy Cantonese-accent mergers (`z=zh`, `n=l`, `-n=-ng`),
//!   and zero uncommitted 15-character AI sentence-guessing lattice.

use std::collections::{HashMap, HashSet};
use std::sync::OnceLock;

use crate::klm::LexiconStore;
use crate::mandarin::{self, BopomofoSyllable};
use crate::user_db::UserLearningCache;

/// Disjoint Hanyu Pinyin lexicon namespaces inside `"KKLM2026"` v2 KLM and `KeyKey.db`.
pub const PINYIN_KEY_PREFIX: &str = "@P:";
pub const PINYIN_TONED_PREFIX: &str = "@PT:";
pub const PINYIN_REV_PREFIX: &str = "@PR:";

const MAX_PINYIN_RAW_BYTES: usize = 36;
const MAX_PINYIN_SYLLABLES: usize = 8;
const MAX_PINYIN_WORD_SYLLABLES: usize = 4;

pub fn is_pinyin_qstring(k: &str) -> bool {
    k.starts_with(PINYIN_KEY_PREFIX)
        || k.starts_with(PINYIN_TONED_PREFIX)
        || k.starts_with(PINYIN_REV_PREFIX)
}

/// Complete closed set of orthodox `《漢語拼音方案》` Putonghua base syllables
/// (`v` represents `ü` strictly after `n` and `l`: `nv`, `lv`, `nve`, `lve`).
/// Non-standard `jv/qv/xv/yv/nue/lue` are intentionally excluded.
const CANONICAL_PINYIN_SYLLABLES: &[&str] = &[
    // Zero-initial vowels & interjections
    "a", "ai", "an", "ang", "ao",
    "e", "ei", "en", "eng", "er",
    "o", "ou",
    // Standalone-only interjections (handled carefully in segmentation so `nh`/`mg` never split)
    "m", "n", "ng", "hm", "hng", "eh",
    // b
    "ba", "bai", "ban", "bang", "bao", "bei", "ben", "beng",
    "bi", "bian", "biao", "bie", "bin", "bing", "bo", "bu",
    // p
    "pa", "pai", "pan", "pang", "pao", "pei", "pen", "peng",
    "pi", "pian", "piao", "pie", "pin", "ping", "po", "pou", "pu",
    // m
    "ma", "mai", "man", "mang", "mao", "me", "mei", "men", "meng",
    "mi", "mian", "miao", "mie", "min", "ming", "miu", "mo", "mou", "mu",
    // f
    "fa", "fan", "fang", "fei", "fen", "feng", "fiao", "fo", "fou", "fu",
    // d
    "da", "dai", "dan", "dang", "dao", "de", "dei", "den", "deng",
    "di", "dia", "dian", "diao", "die", "ding", "diu", "dong", "dou",
    "du", "duan", "dui", "dun", "duo",
    // t
    "ta", "tai", "tan", "tang", "tao", "te", "tei", "teng",
    "ti", "tian", "tiao", "tie", "ting", "tong", "tou",
    "tu", "tuan", "tui", "tun", "tuo",
    // n (strict `nv`, `nve`; NO `nue`)
    "na", "nai", "nan", "nang", "nao", "ne", "nei", "nen", "neng",
    "ni", "nian", "niang", "niao", "nie", "nin", "ning", "niu",
    "nong", "nou", "nu", "nuan", "nun", "nuo", "nv", "nve",
    // l (strict `lv`, `lve`; NO `lue`)
    "la", "lai", "lan", "lang", "lao", "le", "lei", "leng",
    "li", "lia", "lian", "liang", "liao", "lie", "lin", "ling", "liu",
    "lo", "long", "lou", "lu", "luan", "lun", "luo", "lv", "lve",
    // g
    "ga", "gai", "gan", "gang", "gao", "ge", "gei", "gen", "geng",
    "gong", "gou", "gu", "gua", "guai", "guan", "guang", "gui", "gun", "guo",
    // k
    "ka", "kai", "kan", "kang", "kao", "ke", "kei", "ken", "keng",
    "kong", "kou", "ku", "kua", "kuai", "kuan", "kuang", "kui", "kun", "kuo",
    // h
    "ha", "hai", "han", "hang", "hao", "he", "hei", "hen", "heng",
    "hong", "hou", "hu", "hua", "huai", "huan", "huang", "hui", "hun", "huo",
    // j (strict `ju/juan/jue/jun`; NO `jv*`)
    "ji", "jia", "jian", "jiang", "jiao", "jie", "jin", "jing", "jiong", "jiu",
    "ju", "juan", "jue", "jun",
    // q (strict `qu/quan/que/qun`; NO `qv*`)
    "qi", "qia", "qian", "qiang", "qiao", "qie", "qin", "qing", "qiong", "qiu",
    "qu", "quan", "que", "qun",
    // x (strict `xu/xuan/xue/xun`; NO `xv*`)
    "xi", "xia", "xian", "xiang", "xiao", "xie", "xin", "xing", "xiong", "xiu",
    "xu", "xuan", "xue", "xun",
    // zh
    "zha", "zhai", "zhan", "zhang", "zhao", "zhe", "zhei", "zhen", "zheng",
    "zhi", "zhong", "zhou", "zhu", "zhua", "zhuai", "zhuan", "zhuang", "zhui", "zhun", "zhuo",
    // ch
    "cha", "chai", "chan", "chang", "chao", "che", "chen", "cheng",
    "chi", "chong", "chou", "chu", "chua", "chuai", "chuan", "chuang", "chui", "chun", "chuo",
    // sh
    "sha", "shai", "shan", "shang", "shao", "she", "shei", "shen", "sheng",
    "shi", "shou", "shu", "shua", "shuai", "shuan", "shuang", "shui", "shun", "shuo",
    // r
    "ran", "rang", "rao", "re", "ren", "reng", "ri",
    "rong", "rou", "ru", "rua", "ruan", "rui", "run", "ruo",
    // z
    "za", "zai", "zan", "zang", "zao", "ze", "zei", "zen", "zeng",
    "zi", "zong", "zou", "zu", "zuan", "zui", "zun", "zuo",
    // c
    "ca", "cai", "can", "cang", "cao", "ce", "cei", "cen", "ceng",
    "ci", "cong", "cou", "cu", "cuan", "cui", "cun", "cuo",
    // s
    "sa", "sai", "san", "sang", "sao", "se", "sei", "sen", "seng",
    "si", "song", "sou", "su", "suan", "sui", "sun", "suo",
    // y (strict `yu/yuan/yue/yun`; NO `yv*`)
    "ya", "yan", "yang", "yao", "ye", "yi", "yin", "ying", "yo", "yong", "you",
    "yu", "yuan", "yue", "yun",
    // w
    "wa", "wai", "wan", "wang", "wei", "wen", "weng", "wo", "wu",
];

fn syllable_lookup() -> &'static HashMap<&'static str, &'static str> {
    static MAP: OnceLock<HashMap<&'static str, &'static str>> = OnceLock::new();
    MAP.get_or_init(|| {
        let mut m = HashMap::with_capacity(CANONICAL_PINYIN_SYLLABLES.len() * 2);
        for &s in CANONICAL_PINYIN_SYLLABLES {
            m.insert(s, s);
        }
        m
    })
}

fn prefix_set() -> &'static HashSet<&'static str> {
    static SET: OnceLock<HashSet<&'static str>> = OnceLock::new();
    SET.get_or_init(|| {
        let mut set = HashSet::with_capacity(1024);
        for &s in CANONICAL_PINYIN_SYLLABLES {
            if matches!(s, "hm" | "ng") {
                // Keep `ng`/`hm` out of normal typing prefixes so `n` + `g` never fakes an
                // onset and `h` + `m` never enables `簡拼` (`hm` -> 好嗎).
                continue;
            }
            for end in 1..=s.len() {
                set.insert(&s[..end]);
            }
        }
        set
    })
}

/// Returns `true` iff `base` is an interjection-only nasal syllable (`m`, `n`, `ng`, `hm`, `hng`)
/// that must never act as a silent initial in an unseparated multi-syllable string (preventing `nh`
/// from ever splitting into `["n", "h"]`).
pub fn is_standalone_interjection(base: &str) -> bool {
    matches!(base, "m" | "n" | "ng" | "hm" | "hng")
}

pub fn canonical_pinyin_base(s: &str) -> Option<&'static str> {
    syllable_lookup().get(s).copied()
}

pub fn is_valid_pinyin_base(s: &str) -> bool {
    canonical_pinyin_base(s).is_some()
}

pub fn is_valid_pinyin_prefix(s: &str) -> bool {
    !s.is_empty() && s.len() <= 6 && prefix_set().contains(s)
}

/// Converts a single `BopomofoSyllable` (from `McBopomofo` / `bpmf-ext`) into its canonical
/// orthodox `(base, tone: 1..=5)` Putonghua syllable (`nv`/`lv`/`nve`/`lve`, explicit tone `1..=5`).
pub fn bopomofo_syllable_to_canonical_pinyin(syl: BopomofoSyllable) -> Option<(&'static str, u8)> {
    if syl.is_empty() {
        return None;
    }
    let cc = syl.consonant();
    let mvc = syl.middle_vowel();
    let vc = syl.vowel();
    let no_mv_or_v = mvc == 0 && vc == 0;

    let mut consonant = match cc {
        mandarin::B => "b",
        mandarin::P => "p",
        mandarin::M => "m",
        mandarin::F => "f",
        mandarin::D => "d",
        mandarin::T => "t",
        mandarin::N => "n",
        mandarin::L => "l",
        mandarin::G => "g",
        mandarin::K => "k",
        mandarin::H => "h",
        mandarin::J => "j",
        mandarin::Q => "q",
        mandarin::X => "x",
        mandarin::ZH => "zh",
        mandarin::CH => "ch",
        mandarin::SH => "sh",
        mandarin::R => "r",
        mandarin::Z => "z",
        mandarin::C => "c",
        mandarin::S => "s",
        _ => "",
    };
    let mut middle = if no_mv_or_v
        && matches!(
            cc,
            mandarin::J
                | mandarin::Q
                | mandarin::X
                | mandarin::ZH
                | mandarin::CH
                | mandarin::SH
                | mandarin::R
                | mandarin::Z
                | mandarin::C
                | mandarin::S
        )
    {
        "i"
    } else {
        ""
    };

    match mvc {
        mandarin::I => {
            if cc == 0 {
                consonant = "y";
            }
            middle = if vc == 0 || cc != 0 { "i" } else { "" };
        }
        mandarin::U => {
            if cc == 0 {
                consonant = "w";
            }
            middle = if vc == 0 || cc != 0 { "u" } else { "" };
        }
        mandarin::UE => {
            if cc == 0 {
                consonant = "y";
                middle = "u";
            } else if cc == mandarin::N || cc == mandarin::L {
                // Both `ㄋㄩ`/`ㄌㄩ` (`nv`/`lv`) AND `ㄋㄩㄝ`/`ㄌㄩㄝ` (`nve`/`lve`) use `v`!
                middle = "v";
            } else {
                middle = "u";
            }
        }
        _ => {}
    }

    let mut vowel = match vc {
        mandarin::A => "a",
        mandarin::O => "o",
        mandarin::ER => "e",
        mandarin::E => {
            if cc == 0 && mvc == 0 {
                "eh"
            } else {
                "e"
            }
        }
        mandarin::AI => "ai",
        mandarin::EI => "ei",
        mandarin::AO => "ao",
        mandarin::OU => "ou",
        mandarin::AN => "an",
        mandarin::EN => "en",
        mandarin::ANG => "ang",
        mandarin::ENG => "eng",
        mandarin::ERR => "er",
        _ => "",
    };

    if (mvc == mandarin::U || mvc == mandarin::UE) && vc == mandarin::ENG {
        middle = "";
        vowel = if matches!(cc, mandarin::J | mandarin::Q | mandarin::X) {
            "iong"
        } else if cc == 0 && mvc == mandarin::U {
            "eng"
        } else {
            "ong"
        };
    }
    if mvc != 0 && vc == mandarin::EN {
        if cc != 0 || mvc == mandarin::UE {
            vowel = "n";
        } else if mvc == mandarin::U {
            vowel = "en";
        } else {
            vowel = "in";
        }
    }
    if cc != 0 && mvc == mandarin::I && vc == mandarin::OU {
        middle = "";
        vowel = "iu";
    }
    if mvc == mandarin::I && vc == mandarin::ENG {
        middle = "";
        vowel = "ing";
    }
    if cc != 0 && mvc == mandarin::U && vc == mandarin::EI {
        middle = "";
        vowel = "ui";
    }
    // `ㄛ` after `b/p/m/f` is `bo/po/mo/fo`; standalone `ㄛ` is `o`; `u+o` is `uo`.
    // `ㄩㄥ` with zero initial is `yong`.
    if cc == 0 && mvc == mandarin::UE && vc == mandarin::ENG {
        consonant = "y";
        middle = "";
        vowel = "ong";
    }

    let mut buf = String::with_capacity(8);
    buf.push_str(consonant);
    buf.push_str(middle);
    buf.push_str(vowel);

    let base = canonical_pinyin_base(&buf)?;
    let tone = match syl.tone_marker() {
        mandarin::TONE2 => 2,
        mandarin::TONE3 => 3,
        mandarin::TONE4 => 4,
        mandarin::TONE5 => 5,
        _ => 1,
    };
    Some((base, tone))
}

/// Parses a Unicode diacritic Hanyu Pinyin syllable (from `Unihan_Readings.txt` e.g. `lājī`,
/// `lǜ`, `lüè`, `nǚ`, `zhe`, `qǐ`, `ḿ`, `ń`) or numeric syllable (`lv4`, `nve4`, `dao4`, `wo`)
/// into `(canonical_base, tone: 1..=5)`.
/// Unmarked Unicode diacritic syllables (like `zhe` in `kTGHZ2013`) yield neutral tone `5` when
/// `unmarked_is_neutral` is `true`.
pub fn parse_pinyin_syllable_diacritic(
    raw: &str,
    unmarked_is_neutral: bool,
) -> Option<(&'static str, Option<u8>)> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    let mut base = String::with_capacity(trimmed.len() + 2);
    let mut tone: Option<u8> = None;

    let chars: Vec<char> = trimmed.chars().collect();
    let mut i = 0usize;
    while i < chars.len() {
        let ch = chars[i];
        // Handle combining diacritics after base letter (NFD Unihan forms such as `e\u{0302}\u{0304}`, `m\u{0304}`, `n\u{030C}`).
        match ch {
            '\u{0304}' => {
                tone = Some(1);
                i += 1;
                continue;
            }
            '\u{0301}' => {
                tone = Some(2);
                i += 1;
                continue;
            }
            '\u{030C}' => {
                tone = Some(3);
                i += 1;
                continue;
            }
            '\u{0300}' => {
                tone = Some(4);
                i += 1;
                continue;
            }
            '\u{0308}' => {
                // Combining diaeresis on preceding `u` -> `v`
                if base.ends_with('u') {
                    base.pop();
                    base.push('v');
                }
                i += 1;
                continue;
            }
            '\u{0302}' => {
                // Combining circumflex on `e` -> `eh`
                if base == "e" {
                    base.push('h');
                }
                i += 1;
                continue;
            }
            _ => {}
        }

        let mapped = match ch {
            'a' | 'A' => ('a', None),
            'ā' | 'Ā' => ('a', Some(1)),
            'á' | 'Á' => ('a', Some(2)),
            'ǎ' | 'Ǎ' => ('a', Some(3)),
            'à' | 'À' => ('a', Some(4)),
            'o' | 'O' => ('o', None),
            'ō' | 'Ō' => ('o', Some(1)),
            'ó' | 'Ó' => ('o', Some(2)),
            'ǒ' | 'Ǒ' => ('o', Some(3)),
            'ò' | 'Ò' => ('o', Some(4)),
            'e' | 'E' => ('e', None),
            'ē' | 'Ē' => ('e', Some(1)),
            'é' | 'É' => ('e', Some(2)),
            'ě' | 'Ě' => ('e', Some(3)),
            'è' | 'È' => ('e', Some(4)),
            'ê' | 'Ê' => {
                base.push_str("eh");
                i += 1;
                continue;
            }
            'ế' | 'Ế' => {
                base.push_str("eh");
                tone = Some(2);
                i += 1;
                continue;
            }
            'ề' | 'Ề' => {
                base.push_str("eh");
                tone = Some(4);
                i += 1;
                continue;
            }
            'i' | 'I' => ('i', None),
            'ī' | 'Ī' => ('i', Some(1)),
            'í' | 'Í' => ('i', Some(2)),
            'ǐ' | 'Ǐ' => ('i', Some(3)),
            'ì' | 'Ì' => ('i', Some(4)),
            'u' | 'U' => ('u', None),
            'ū' | 'Ū' => ('u', Some(1)),
            'ú' | 'Ú' => ('u', Some(2)),
            'ǔ' | 'Ǔ' => ('u', Some(3)),
            'ù' | 'Ù' => ('u', Some(4)),
            'ü' | 'Ü' | 'v' | 'V' => ('v', None),
            'ǖ' | 'Ǖ' => ('v', Some(1)),
            'ǘ' | 'Ǘ' => ('v', Some(2)),
            'ǚ' | 'Ǚ' => ('v', Some(3)),
            'ǜ' | 'Ǜ' => ('v', Some(4)),
            'ḿ' | 'Ḿ' => ('m', Some(2)),
            'ń' | 'Ń' => ('n', Some(2)),
            'ň' | 'Ň' => ('n', Some(3)),
            'ǹ' | 'Ǹ' => ('n', Some(4)),
            'ɡ' => ('g', None),
            '1'..='5' if i + 1 == chars.len() => {
                tone = Some((ch as u8) - b'0');
                i += 1;
                continue;
            }
            c if c.is_ascii_alphabetic() => (c.to_ascii_lowercase(), None),
            _ => return None,
        };
        base.push(mapped.0);
        if let Some(t) = mapped.1 {
            tone = Some(t);
        }
        i += 1;
    }

    // In Unihan / standard orthography, `ü` after `j/q/x/y` (rarely written explicitly in dictionaries)
    // normalizes to `u` ONLY when parsing Unicode `ü` from upstream dictionaries, NOT from keyboard `v`!
    // Keyboard `v` validation uses `canonical_pinyin_base` directly so `jv/qv/xv/yv` are strictly rejected.
    if trimmed.contains(['ü', 'Ü', 'ǖ', 'ǘ', 'ǚ', 'ǜ', '\u{0308}'])
        && (base.starts_with("jv")
            || base.starts_with("qv")
            || base.starts_with("xv")
            || base.starts_with("yv"))
    {
        base = base.replacen('v', "u", 1);
    }

    // Handle `r` erhua suffix in dictionary entries like `yīr`? No — only standard syllables.
    let canon = canonical_pinyin_base(&base)?;
    let final_tone = match tone {
        Some(t) => Some(t),
        None if unmarked_is_neutral => Some(5),
        None => None,
    };
    Some((canon, final_tone))
}

/// Splits a numeric ASCII Pinyin syllable (e.g. `"lv4"`, `"dao4"`, `"wo"`, `"nve"`) into
/// `(canonical_base, Option<tone 1..=5>)`. Enforces strict `《漢語拼音方案》` (`jv/qv/xv/yv` rejected).
pub fn split_pinyin_syllable_ascii(raw: &str) -> Option<(&'static str, Option<u8>)> {
    let trimmed = raw.trim().to_ascii_lowercase();
    if trimmed.is_empty() || !trimmed.is_ascii() {
        return None;
    }
    let bytes = trimmed.as_bytes();
    let (stem, tone) = if bytes.len() >= 2 && (b'1'..=b'5').contains(&bytes[bytes.len() - 1]) {
        (&trimmed[..bytes.len() - 1], Some(bytes[bytes.len() - 1] - b'0'))
    } else {
        (trimmed.as_str(), None)
    };
    let canon = canonical_pinyin_base(stem)?;
    Some((canon, tone))
}

/// Formats a canonical `(base, tone: 1..=5)` syllable into standard `《漢語拼音方案》`
/// diacritic notation (`a > o/e > iu/ui (mark second)`, `v -> ü` for `nv/lv/nve/lve`).
pub fn format_pinyin_diacritic(base: &str, tone: u8) -> String {
    if base == "eh" {
        return match tone {
            1 => "ê̄".to_string(),
            2 => "ế".to_string(),
            3 => "ê̌".to_string(),
            4 => "ề".to_string(),
            _ => "ê".to_string(),
        };
    }
    let mark_vowel = |v: char, t: u8| -> char {
        match (v, t) {
            ('a', 1) => 'ā', ('a', 2) => 'á', ('a', 3) => 'ǎ', ('a', 4) => 'à',
            ('o', 1) => 'ō', ('o', 2) => 'ó', ('o', 3) => 'ǒ', ('o', 4) => 'ò',
            ('e', 1) => 'ē', ('e', 2) => 'é', ('e', 3) => 'ě', ('e', 4) => 'è',
            ('i', 1) => 'ī', ('i', 2) => 'í', ('i', 3) => 'ǐ', ('i', 4) => 'ì',
            ('u', 1) => 'ū', ('u', 2) => 'ú', ('u', 3) => 'ǔ', ('u', 4) => 'ù',
            ('v', 1) => 'ǖ', ('v', 2) => 'ǘ', ('v', 3) => 'ǚ', ('v', 4) => 'ǜ',
            ('v', _) => 'ü',
            ('n', 2) => 'ń', ('n', 3) => 'ň', ('n', 4) => 'ǹ',
            ('m', 2) => 'ḿ',
            (c, _) => c,
        }
    };

    let chars: Vec<char> = base.chars().collect();
    if !(1..=4).contains(&tone) {
        return chars
            .into_iter()
            .map(|c| if c == 'v' { 'ü' } else { c })
            .collect();
    }

    // Official 《漢語拼音方案》 tone mark placement priority:
    // 1. `a` if present
    // 2. `o` or `e` if present
    // 3. in `iu` or `ui`, mark the second vowel (`u` or `i`)
    // 4. otherwise the single remaining vowel (`i`, `u`, `v`), or nasal `m`/`n` for interjections.
    let target_idx = chars
        .iter()
        .position(|&c| c == 'a')
        .or_else(|| chars.iter().position(|&c| c == 'o' || c == 'e'))
        .or_else(|| {
            if let Some(p) = base.find("iu") {
                Some(p + 1)
            } else if let Some(p) = base.find("ui") {
                Some(p + 1)
            } else {
                chars
                    .iter()
                    .position(|&c| matches!(c, 'i' | 'u' | 'v'))
                    .or_else(|| chars.iter().position(|&c| matches!(c, 'm' | 'n')))
            }
        });

    let mut out = String::with_capacity(base.len() + 2);
    for (idx, ch) in chars.into_iter().enumerate() {
        if Some(idx) == target_idx {
            out.push(mark_vowel(ch, tone));
        } else if ch == 'v' {
            out.push('ü');
        } else {
            out.push(ch);
        }
    }
    out
}

/// Formats a stored `@PR:` space-separated toned reading string (e.g. `"zhe5 zhao2 zhuo2"`)
/// into `《漢語拼音方案》` tone-marked readings (e.g. `["zhe", "zháo", "zhuó"]`).
pub fn lookup_pinyin_readings<'a>(lexicon: &'a LexiconStore, ch: &str) -> Vec<&'a str> {
    if ch.is_empty() {
        return Vec::new();
    }
    let key = format!("{PINYIN_REV_PREFIX}{ch}");
    let hits = lexicon.find_unigrams(&key);
    let mut out = Vec::new();
    for h in hits {
        for tok in h.value.split_whitespace() {
            if !tok.is_empty() && !out.contains(&tok) {
                out.push(tok);
            }
        }
    }
    out
}

pub fn format_toned_token_diacritic(tok: &str) -> String {
    if let Some((base, Some(tone))) = split_pinyin_syllable_ascii(tok) {
        format_pinyin_diacritic(base, tone)
    } else if let Some((base, None)) = split_pinyin_syllable_ascii(tok) {
        format_pinyin_diacritic(base, 5)
    } else {
        tok.to_string()
    }
}

/// Parses a user-entered Hanyu Pinyin reading string for PhraseBridge (`pinyin:wei4 sheng1`,
/// `pinyin:wei sheng`, `拼:wei,sheng`, `@P:wei-sheng`, `@PT:wei4-sheng1`) into its canonical
/// `@P:` or `@PT:` `user_unigrams.qstring`.
pub fn parse_user_pinyin_qstring(
    reading: &str,
    expected_syllables: usize,
    enforce_count: bool,
) -> Option<String> {
    let trimmed = reading.trim();
    if trimmed.is_empty() {
        return None;
    }
    if let Some(rest) = trimmed.strip_prefix(PINYIN_KEY_PREFIX) {
        let parts: Vec<&str> = rest.split('-').filter(|s| !s.is_empty()).collect();
        if parts.is_empty() || (enforce_count && parts.len() != expected_syllables) {
            return None;
        }
        let mut bases = Vec::with_capacity(parts.len());
        for p in parts {
            let (b, t) = split_pinyin_syllable_ascii(p)?;
            if t.is_some() {
                return None;
            }
            bases.push(b);
        }
        return Some(format!("{PINYIN_KEY_PREFIX}{}", bases.join("-")));
    }
    if let Some(rest) = trimmed.strip_prefix(PINYIN_TONED_PREFIX) {
        let parts: Vec<&str> = rest.split('-').filter(|s| !s.is_empty()).collect();
        if parts.is_empty() || (enforce_count && parts.len() != expected_syllables) {
            return None;
        }
        let mut toned = Vec::with_capacity(parts.len());
        for p in parts {
            let (b, t) = split_pinyin_syllable_ascii(p)?;
            let tone = t?;
            toned.push(format!("{b}{tone}"));
        }
        return Some(format!("{PINYIN_TONED_PREFIX}{}", toned.join("-")));
    }

    // Explicit scheme prefix required for PhraseBridge so ASCII Cantonese readings aren't hijacked.
    let (explicit_toned_prefix, body) = if let Some(rest) = trimmed
        .strip_prefix("拼調:")
        .or_else(|| trimmed.strip_prefix("拼調："))
        .or_else(|| trimmed.strip_prefix("拼调:"))
        .or_else(|| trimmed.strip_prefix("拼调："))
    {
        (true, rest)
    } else if let Some(rest) = trimmed
        .strip_prefix("pinyin:")
        .or_else(|| trimmed.strip_prefix("Pinyin:"))
        .or_else(|| trimmed.strip_prefix("PINYIN:"))
        .or_else(|| trimmed.strip_prefix("pinyin："))
        .or_else(|| trimmed.strip_prefix("拼:"))
        .or_else(|| trimmed.strip_prefix("拼："))
    {
        (false, rest)
    } else {
        return None;
    };

    let raw_tokens: Vec<&str> = body
        .split(|c: char| c == ',' || c == '，' || c == '\'' || c == '-' || c.is_whitespace())
        .filter(|s| !s.is_empty())
        .collect();
    if raw_tokens.is_empty() || (enforce_count && raw_tokens.len() != expected_syllables) {
        return None;
    }

    let mut bases = Vec::with_capacity(raw_tokens.len());
    let mut tones = Vec::with_capacity(raw_tokens.len());
    let mut all_toned = true;
    for tok in raw_tokens {
        let (b, t) = parse_pinyin_syllable_diacritic(tok, false)
            .or_else(|| split_pinyin_syllable_ascii(tok))?;
        bases.push(b);
        if let Some(tone) = t {
            tones.push(tone);
        } else {
            all_toned = false;
        }
    }
    if explicit_toned_prefix {
        if !all_toned {
            return None;
        }
        let joined: Vec<String> = bases
            .iter()
            .zip(tones.iter())
            .map(|(b, t)| format!("{b}{t}"))
            .collect();
        Some(format!("{PINYIN_TONED_PREFIX}{}", joined.join("-")))
    } else {
        Some(format!("{PINYIN_KEY_PREFIX}{}", bases.join("-")))
    }
}

pub fn pinyin_qstring_to_user_reading(qstring: &str) -> Option<String> {
    if let Some(rest) = qstring.strip_prefix(PINYIN_KEY_PREFIX) {
        if rest.is_empty() {
            return None;
        }
        return Some(format!("拼:{}", rest.replace('-', ",")));
    }
    if let Some(rest) = qstring.strip_prefix(PINYIN_TONED_PREFIX) {
        if rest.is_empty() {
            return None;
        }
        return Some(format!("拼調:{}", rest.replace('-', ",")));
    }
    None
}

// ---------------------------------------------------------------------------
// Orthodox Full-Syllable Segmentation & Progressive Candidate Composer
// ---------------------------------------------------------------------------

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PinyinToken {
    pub text: String,
    pub is_complete: bool,
    pub tone: Option<u8>, // 1..=5
    pub raw_end_byte: usize,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PinyinCandidate {
    pub text: String,
    pub span_syllables: usize,
    pub consume_raw_bytes: usize,
    pub qstring: String,
    pub score_bits: i64,
}

/// Segments an unseparated lowercase ASCII run into minimum-count valid `《漢語拼音方案》`
/// complete syllables, optionally followed by a single trailing valid syllable prefix (`allow_trailing_prefix`).
/// Returns up to 4 minimum-count valid parses (e.g. `fangan` -> `[["fang", "an"], ["fan", "gan"]]`).
/// Never allows standalone-only interjections (`m/n/ng/hm/hng`) as non-final syllables, so `nh`/`xg`
/// strictly return empty!
fn segment_alpha_run(
    run: &str,
    allow_trailing_prefix: bool,
    allow_standalone_interjection: bool,
) -> Vec<(Vec<&str>, Option<&str>)> {
    let n = run.len();
    if n == 0 {
        return vec![(Vec::new(), None)];
    }
    if allow_standalone_interjection && is_standalone_interjection(run) {
        return vec![(vec![run], None)];
    }

    // DP for minimum number of complete syllables reaching each byte offset `0..=n`.
    let mut min_cost = vec![usize::MAX; n + 1];
    min_cost[0] = 0;
    for i in 0..n {
        if min_cost[i] == usize::MAX {
            continue;
        }
        let max_len = (n - i).min(6);
        for len in 1..=max_len {
            let sub = &run[i..i + len];
            if is_valid_pinyin_base(sub) && !is_standalone_interjection(sub) {
                let cand = min_cost[i] + 1;
                if cand < min_cost[i + len] {
                    min_cost[i + len] = cand;
                }
            }
        }
    }

    // Helper to reconstruct up to `limit` shortest complete-syllable parses for `run[..end]`.
    fn collect_complete<'a>(
        run: &'a str,
        end: usize,
        min_cost: &[usize],
        cur: &mut Vec<&'a str>,
        out: &mut Vec<Vec<&'a str>>,
        limit: usize,
    ) {
        if out.len() >= limit {
            return;
        }
        if end == 0 {
            let mut rev = cur.clone();
            rev.reverse();
            out.push(rev);
            return;
        }
        let target_cost = min_cost[end];
        if target_cost == usize::MAX {
            return;
        }
        // Prefer longer leading syllables (`fang`+`an` alongside `fan`+`gan`) deterministically.
        let max_len = end.min(6);
        for len in (1..=max_len).rev() {
            let start = end - len;
            if min_cost[start] != usize::MAX && min_cost[start] + 1 == target_cost {
                let sub = &run[start..end];
                if is_valid_pinyin_base(sub) && !is_standalone_interjection(sub) {
                    cur.push(sub);
                    collect_complete(run, start, min_cost, cur, out, limit);
                    cur.pop();
                    if out.len() >= limit {
                        return;
                    }
                }
            }
        }
    }

    if min_cost[n] != usize::MAX {
        let mut parses = Vec::new();
        let mut cur = Vec::new();
        collect_complete(run, n, &min_cost, &mut cur, &mut parses, 4);
        if !parses.is_empty() {
            return parses.into_iter().map(|p| (p, None)).collect();
        }
    }

    if !allow_trailing_prefix {
        return Vec::new();
    }

    // Not completely segmentable: find the split with minimum complete syllables + valid trailing prefix.
    let mut best_cost = usize::MAX;
    let mut best_split: Option<usize> = None;
    for split in (0..n).rev() {
        let rem = &run[split..];
        if rem.len() > 6 || !is_valid_pinyin_prefix(rem) {
            continue;
        }
        if min_cost[split] != usize::MAX {
            let total = min_cost[split] + 1;
            if total < best_cost {
                best_cost = total;
                best_split = Some(split);
            }
        }
    }

    if let Some(split) = best_split {
        let rem = &run[split..];
        let mut parses = Vec::new();
        let mut cur = Vec::new();
        collect_complete(run, split, &min_cost, &mut cur, &mut parses, 2);
        return parses.into_iter().map(|p| (p, Some(rem))).collect();
    }

    Vec::new()
}

/// Parses a full raw Hanyu Pinyin input stream containing `a..z`, explicit `'` separators,
/// and optional syllable-terminating tone digits `1..5` into candidate segmentations of `PinyinToken`.
pub fn parse_pinyin_stream(raw: &str) -> Vec<Vec<PinyinToken>> {
    if raw.is_empty() || raw.len() > MAX_PINYIN_RAW_BYTES {
        return Vec::new();
    }
    let bytes = raw.as_bytes();
    // Split raw stream into chunks bounded by explicit `'` or tone digit `1..5`.
    // Each chunk is `(start_byte, end_byte, alpha_slice, explicit_tone, had_trailing_delim)`.
    let mut chunks: Vec<(usize, usize, &str, Option<u8>, bool)> = Vec::new();
    let mut pos = 0usize;
    while pos < bytes.len() {
        if bytes[pos] == b'\'' {
            // Leading or double apostrophe is invalid.
            return Vec::new();
        }
        let start = pos;
        while pos < bytes.len() && bytes[pos].is_ascii_lowercase() {
            pos += 1;
        }
        let alpha_end = pos;
        if alpha_end == start {
            return Vec::new();
        }
        let mut tone = None;
        let mut delim = false;
        if pos < bytes.len() && (b'1'..=b'5').contains(&bytes[pos]) {
            tone = Some(bytes[pos] - b'0');
            pos += 1;
            delim = true;
            if pos < bytes.len() && bytes[pos] == b'\'' {
                pos += 1;
            }
        } else if pos < bytes.len() && bytes[pos] == b'\'' {
            pos += 1;
            delim = true;
        }
        chunks.push((start, pos, &raw[start..alpha_end], tone, delim));
    }

    let mut results: Vec<Vec<PinyinToken>> = vec![Vec::new()];
    let chunk_count = chunks.len();
    for (ci, &(start, chunk_end, alpha, explicit_tone, had_delim)) in chunks.iter().enumerate() {
        let is_last = ci + 1 == chunk_count;
        let allow_prefix = is_last && !had_delim && explicit_tone.is_none();
        let allow_interjection = is_last || had_delim;
        let sub_parses = segment_alpha_run(alpha, allow_prefix, allow_interjection);
        if sub_parses.is_empty() {
            return Vec::new();
        }
        let mut next_results: Vec<Vec<PinyinToken>> = Vec::new();
        for base_vec in &results {
            for (complete_syls, trailing_pref) in &sub_parses {
                if explicit_tone.is_some() && trailing_pref.is_some() {
                    continue;
                }
                let mut combined = base_vec.clone();
                let mut byte_cursor = start;
                let total_complete = complete_syls.len();
                for (si, &syl) in complete_syls.iter().enumerate() {
                    byte_cursor += syl.len();
                    let is_chunk_tail = si + 1 == total_complete && trailing_pref.is_none();
                    let tok_tone = if is_chunk_tail { explicit_tone } else { None };
                    let end_b = if is_chunk_tail { chunk_end } else { byte_cursor };
                    combined.push(PinyinToken {
                        text: syl.to_string(),
                        is_complete: true,
                        tone: tok_tone,
                        raw_end_byte: end_b,
                    });
                }
                if let Some(pref) = trailing_pref {
                    byte_cursor += pref.len();
                    combined.push(PinyinToken {
                        text: (*pref).to_string(),
                        is_complete: false,
                        tone: None,
                        raw_end_byte: byte_cursor.max(chunk_end),
                    });
                }
                if combined.len() <= MAX_PINYIN_SYLLABLES {
                    next_results.push(combined);
                    if next_results.len() >= 4 {
                        break;
                    }
                }
            }
            if next_results.len() >= 4 {
                break;
            }
        }
        if next_results.is_empty() {
            return Vec::new();
        }
        results = next_results;
    }

    results
}

#[derive(Debug, Clone, Default)]
pub struct HanyuPinyinComposer {
    raw_input: String,
    tab_tone_override: Option<u8>, // 1..=5 applied to the last complete syllable via Tab
}

impl HanyuPinyinComposer {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn clear(&mut self) {
        self.raw_input.clear();
        self.tab_tone_override = None;
    }

    pub fn is_empty(&self) -> bool {
        self.raw_input.is_empty()
    }

    pub fn raw_ascii_text(&self) -> String {
        self.raw_input.clone()
    }

    pub fn tab_tone(&self) -> Option<u8> {
        self.tab_tone_override
    }

    /// Returns `true` iff the current trailing token is a complete untoned syllable that can
    /// accept a numeric tone digit `1..5` (used when `AllowNumericToneInput` is enabled).
    pub fn can_accept_tone_digit(&self) -> bool {
        if self.raw_input.is_empty() || self.raw_input.len() >= MAX_PINYIN_RAW_BYTES {
            return false;
        }
        if self.raw_input.ends_with('\'')
            || self
                .raw_input
                .as_bytes()
                .last()
                .map(|b| b.is_ascii_digit())
                .unwrap_or(false)
        {
            return false;
        }
        let parses = parse_pinyin_stream(&self.raw_input);
        parses.iter().any(|tokens| {
            tokens
                .last()
                .map(|t| t.is_complete && t.tone.is_none())
                .unwrap_or(false)
        })
    }

    pub fn push_letter(&mut self, ch: char) -> bool {
        let lc = ch.to_ascii_lowercase();
        if !lc.is_ascii_lowercase() || self.raw_input.len() >= MAX_PINYIN_RAW_BYTES {
            return false;
        }
        let mut trial = self.raw_input.clone();
        trial.push(lc);
        if parse_pinyin_stream(&trial).is_empty() {
            return false;
        }
        self.raw_input = trial;
        self.tab_tone_override = None;
        true
    }

    pub fn push_apostrophe(&mut self) -> bool {
        if self.raw_input.is_empty()
            || self.raw_input.len() >= MAX_PINYIN_RAW_BYTES
            || self.raw_input.ends_with('\'')
        {
            return false;
        }
        // Only allow `'` after a complete syllable.
        let parses = parse_pinyin_stream(&self.raw_input);
        let ends_complete = parses
            .iter()
            .any(|tokens| tokens.last().map(|t| t.is_complete).unwrap_or(false));
        if !ends_complete {
            return false;
        }
        self.raw_input.push('\'');
        self.tab_tone_override = None;
        true
    }

    pub fn push_tone_digit(&mut self, digit: char) -> bool {
        if !('1'..='5').contains(&digit) || !self.can_accept_tone_digit() {
            return false;
        }
        let mut trial = self.raw_input.clone();
        trial.push(digit);
        if parse_pinyin_stream(&trial).is_empty() {
            return false;
        }
        self.raw_input = trial;
        self.tab_tone_override = None;
        true
    }

    /// Cycles the live tone filter on the trailing complete syllable (`None -> 1 -> 2 -> 3 -> 4 -> 5 -> None`).
    pub fn cycle_tab_tone(&mut self) -> bool {
        if self.raw_input.is_empty() {
            return false;
        }
        let parses = parse_pinyin_stream(&self.raw_input);
        let can_tone_last = parses
            .iter()
            .any(|tokens| tokens.last().map(|t| t.is_complete && t.tone.is_none()).unwrap_or(false));
        if !can_tone_last {
            return false;
        }
        self.tab_tone_override = match self.tab_tone_override {
            None => Some(1),
            Some(1) => Some(2),
            Some(2) => Some(3),
            Some(3) => Some(4),
            Some(4) => Some(5),
            Some(_) => None,
        };
        true
    }

    pub fn backspace(&mut self) -> bool {
        if self.tab_tone_override.is_some() {
            self.tab_tone_override = None;
            return true;
        }
        self.raw_input.pop().is_some()
    }

    /// Consumes the prefix of `raw_input` corresponding to a selected candidate (progressive commit).
    pub fn consume_prefix_bytes(&mut self, consume_bytes: usize) {
        if consume_bytes >= self.raw_input.len() {
            self.raw_input.clear();
            self.tab_tone_override = None;
            return;
        }
        let rest = self.raw_input[consume_bytes..].trim_start_matches('\'').to_string();
        self.raw_input = rest;
        if self.raw_input.is_empty() {
            self.tab_tone_override = None;
        }
    }

    /// Greedily resolves the full composing buffer into its top committed Chinese string without
    /// discarding unconsumed trailing syllables (used by punctuation, Shift+Letter, and residue flush).
    pub fn resolve_full_buffer(
        &self,
        lexicon: &LexiconStore,
        user_cache: &UserLearningCache,
        use_dynamic_frequency: bool,
        use_encoding: &str,
        encoding_filter: impl Fn(&str, &str) -> bool,
    ) -> String {
        if self.raw_input.is_empty() {
            return String::new();
        }
        let mut cursor = self.clone();
        let mut out = String::new();
        for _ in 0..MAX_PINYIN_SYLLABLES {
            if cursor.is_empty() {
                break;
            }
            let cands = cursor.collect_candidates(
                lexicon,
                user_cache,
                use_dynamic_frequency,
                use_encoding,
                &encoding_filter,
            );
            if let Some(first) = cands.first() {
                out.push_str(&first.text);
                if first.consume_raw_bytes == 0 {
                    break;
                }
                cursor.consume_prefix_bytes(first.consume_raw_bytes);
            } else {
                out.push_str(&cursor.raw_ascii_text());
                break;
            }
        }
        out
    }

    /// Returns space-separated orthodox Pinyin preedit string (e.g. `"wei sheng"`, `"dào"`, `"lv"`).
    pub fn formatted_preedit(&self) -> String {
        if self.raw_input.is_empty() {
            return String::new();
        }
        let parses = parse_pinyin_stream(&self.raw_input);
        let Some(tokens) = parses.first() else {
            return self.raw_input.clone();
        };
        let mut parts = Vec::with_capacity(tokens.len());
        let last_idx = tokens.len().saturating_sub(1);
        for (i, tok) in tokens.iter().enumerate() {
            let eff_tone = tok.tone.or_else(|| {
                if i == last_idx && tok.is_complete {
                    self.tab_tone_override
                } else {
                    None
                }
            });
            if tok.is_complete {
                if let Some(t) = eff_tone {
                    parts.push(format_pinyin_diacritic(&tok.text, t));
                } else {
                    parts.push(tok.text.replace('v', "ü"));
                }
            } else {
                parts.push(tok.text.replace('v', "ü"));
            }
        }
        let mut out = parts.join(" ");
        if self.raw_input.ends_with('\'') {
            out.push('\'');
        }
        out
    }

    /// Collects orthodox Traditional Chinese word & single-character candidates from `LexiconStore`
    /// and `UserLearningCache` across all minimum-count valid parses.
    pub fn collect_candidates(
        &self,
        lexicon: &LexiconStore,
        user_cache: &UserLearningCache,
        use_dynamic_frequency: bool,
        use_encoding: &str,
        encoding_filter: impl Fn(&str, &str) -> bool,
    ) -> Vec<PinyinCandidate> {
        if self.raw_input.is_empty() {
            return Vec::new();
        }
        let parses = parse_pinyin_stream(&self.raw_input);
        if parses.is_empty() {
            return Vec::new();
        }

        let mut best_by_text: HashMap<String, PinyinCandidate> = HashMap::new();
        let mut insert_cand = |cand: PinyinCandidate| {
            best_by_text
                .entry(cand.text.clone())
                .and_modify(|existing| {
                    if cand.span_syllables > existing.span_syllables
                        || (cand.span_syllables == existing.span_syllables
                            && cand.score_bits > existing.score_bits)
                    {
                        *existing = cand.clone();
                    }
                })
                .or_insert(cand);
        };

        for tokens in &parses {
            let complete_count = tokens.iter().take_while(|t| t.is_complete).count();
            if complete_count == 0 {
                continue;
            }
            let max_span = complete_count.min(MAX_PINYIN_WORD_SYLLABLES);
            let total_tokens = tokens.len();

            for span in (1..=max_span).rev() {
                let slice = &tokens[..span];
                let consume_bytes = slice[span - 1].raw_end_byte;
                let mut base_parts: Vec<&str> = Vec::with_capacity(span);
                let mut toned_parts: Vec<String> = Vec::with_capacity(span);
                let mut any_toned = false;
                let mut all_toned = true;

                for (i, tok) in slice.iter().enumerate() {
                    let eff_tone = tok.tone.or_else(|| {
                        if i + 1 == total_tokens {
                            self.tab_tone_override
                        } else {
                            None
                        }
                    });
                    base_parts.push(tok.text.as_str());
                    if let Some(t) = eff_tone {
                        any_toned = true;
                        toned_parts.push(format!("{}{t}", tok.text));
                    } else {
                        all_toned = false;
                        toned_parts.push(tok.text.clone());
                    }
                }

                let base_q = format!("{PINYIN_KEY_PREFIX}{}", base_parts.join("-"));
                let toned_q = if all_toned {
                    Some(format!("{PINYIN_TONED_PREFIX}{}", toned_parts.join("-")))
                } else {
                    None
                };

                // Query exact `@PT:` when all syllables have tones, else `@P:` (filtering partially toned
                // multi-syllable words against `@PR:` per-char readings so tone constraints hold strictly).
                let primary_q = toned_q.as_deref().unwrap_or(base_q.as_str());
                let mut hits: Vec<(String, f32, String)> = Vec::new();

                // 1. User-added phrases from `user_cache.unigrams`
                for q_probe in [toned_q.as_deref(), Some(base_q.as_str())]
                    .into_iter()
                    .flatten()
                {
                    if let Some(u_entries) = user_cache.unigrams.get(q_probe) {
                        for (val, prob, _) in u_entries {
                            if user_cache.exclusions.contains(&(primary_q.to_string(), val.clone()))
                                || user_cache.exclusions.contains(&(q_probe.to_string(), val.clone()))
                                || user_cache.exclusions.contains(&(base_q.clone(), val.clone()))
                            {
                                continue;
                            }
                            if any_toned
                                && q_probe == base_q
                                && !word_matches_tone_constraints(lexicon, val, slice, total_tokens, self.tab_tone_override)
                            {
                                continue;
                            }
                            hits.push((val.clone(), prob + 4.0, q_probe.to_string()));
                        }
                    }
                }

                // 2. System lexicon hits
                let sys_hits = lexicon.find_unigrams(primary_q);
                for h in sys_hits {
                    let val = h.value;
                    if user_cache.exclusions.contains(&(primary_q.to_string(), val.to_string()))
                        || user_cache.exclusions.contains(&(base_q.clone(), val.to_string()))
                    {
                        continue;
                    }
                    if any_toned
                        && !all_toned
                        && !word_matches_tone_constraints(lexicon, val, slice, total_tokens, self.tab_tone_override)
                    {
                        continue;
                    }
                    if !use_encoding.is_empty() && !encoding_filter(use_encoding, val) {
                        continue;
                    }
                    hits.push((val.to_string(), h.log_prob, primary_q.to_string()));
                }

                // Fallback: when `all_toned` is true on a multi-syllable word (`span >= 2`) and
                // `@PT:` had no direct word row, also check `@P:` filtered strictly by exact per-char
                // tone constraints (covers textbook sandhi / alternate compound tones cleanly).
                if span >= 2 && all_toned {
                    for h in lexicon.find_unigrams(&base_q) {
                        let val = h.value;
                        if user_cache.exclusions.contains(&(primary_q.to_string(), val.to_string()))
                            || user_cache.exclusions.contains(&(base_q.clone(), val.to_string()))
                        {
                            continue;
                        }
                        if !word_matches_tone_constraints(lexicon, val, slice, total_tokens, self.tab_tone_override) {
                            continue;
                        }
                        if !use_encoding.is_empty() && !encoding_filter(use_encoding, val) {
                            continue;
                        }
                        hits.push((val.to_string(), h.log_prob - 0.10, base_q.clone()));
                    }
                }

                for (val, base_prob, qkey) in hits {
                    let mut eff_score = base_prob;
                    if use_dynamic_frequency {
                        let freq_entry = user_cache
                            .candidate_freqs
                            .get(&qkey)
                            .and_then(|m| m.get(&val))
                            .or_else(|| {
                                user_cache
                                    .candidate_freqs
                                    .get(&base_q)
                                    .and_then(|m| m.get(&val))
                            });
                        if let Some(&(use_cnt, last_seq)) = freq_entry {
                            // Bounded dynamic boost so user picks rise cleanly without breaking multi-syllable precedence.
                            let freq_boost =
                                1.0 + (0.55 * ((1 + use_cnt.max(0)) as f32).ln()).min(1.8);
                            let recency = ((last_seq.max(0) as f32) * 1e-6).min(0.15);
                            eff_score += freq_boost + recency;
                        }
                    }
                    let score_bits = (eff_score * 10000.0).round() as i64;
                    insert_cand(PinyinCandidate {
                        text: val,
                        span_syllables: span,
                        consume_raw_bytes: consume_bytes,
                        qstring: qkey,
                        score_bits,
                    });
                }
            }
        }

        let mut list: Vec<PinyinCandidate> = best_by_text.into_values().collect();
        // Exact full-word matches rank ahead of shorter prefixes and single chars;
        // within the same span, rank strictly by calibrated Putonghua + HK EDB score descending.
        list.sort_by(|a, b| {
            b.span_syllables
                .cmp(&a.span_syllables)
                .then_with(|| b.score_bits.cmp(&a.score_bits))
                .then_with(|| a.text.cmp(&b.text))
        });
        list.truncate(200);
        list
    }
}

fn word_matches_tone_constraints(
    lexicon: &LexiconStore,
    word: &str,
    tokens: &[PinyinToken],
    total_tokens: usize,
    tab_tone: Option<u8>,
) -> bool {
    let chars: Vec<char> = word.chars().collect();
    if chars.len() != tokens.len() {
        return false;
    }
    for (idx, (&ch, tok)) in chars.iter().zip(tokens.iter()).enumerate() {
        let eff_tone = tok.tone.or_else(|| {
            if idx + 1 == total_tokens {
                tab_tone
            } else {
                None
            }
        });
        let Some(req_tone) = eff_tone else {
            continue;
        };
        let target_key = format!("{PINYIN_TONED_PREFIX}{}{req_tone}", tok.text);
        let ch_s = ch.to_string();
        let found = lexicon
            .find_unigrams(&target_key)
            .iter()
            .any(|h| h.value == ch_s);
        if !found {
            return false;
        }
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_scheme_of_hanyu_pinyin_orthodoxy() {
        // Strict `ü -> v` after n/l, `u` after j/q/x/y
        assert!(is_valid_pinyin_base("nv"));
        assert!(is_valid_pinyin_base("lv"));
        assert!(is_valid_pinyin_base("nve"));
        assert!(is_valid_pinyin_base("lve"));
        assert!(is_valid_pinyin_base("ju"));
        assert!(is_valid_pinyin_base("qu"));
        assert!(is_valid_pinyin_base("xu"));
        assert!(is_valid_pinyin_base("yu"));
        assert!(is_valid_pinyin_base("jue"));
        assert!(is_valid_pinyin_base("xue"));

        // Non-standard spellings strictly rejected
        assert!(!is_valid_pinyin_base("jv"));
        assert!(!is_valid_pinyin_base("qv"));
        assert!(!is_valid_pinyin_base("xv"));
        assert!(!is_valid_pinyin_base("yv"));
        assert!(!is_valid_pinyin_base("jve"));
        assert!(!is_valid_pinyin_base("nue"));
        assert!(!is_valid_pinyin_base("lue"));

        // Zero 簡拼: `nh` and `xg` must fail stream parsing completely
        assert!(parse_pinyin_stream("nh").is_empty());
        assert!(parse_pinyin_stream("xg").is_empty());
        assert!(parse_pinyin_stream("jv").is_empty());
        assert!(parse_pinyin_stream("qv").is_empty());
        assert!(parse_pinyin_stream("xv").is_empty());
    }

    #[test]
    fn test_segmentation_apostrophe_and_tones() {
        let p1 = parse_pinyin_stream("xianggang");
        assert_eq!(p1[0].iter().map(|t| t.text.as_str()).collect::<Vec<_>>(), vec!["xiang", "gang"]);

        let p2 = parse_pinyin_stream("xi'an");
        assert_eq!(p2[0].iter().map(|t| t.text.as_str()).collect::<Vec<_>>(), vec!["xi", "an"]);

        let p3 = parse_pinyin_stream("xian");
        assert_eq!(p3[0].iter().map(|t| t.text.as_str()).collect::<Vec<_>>(), vec!["xian"]);

        let p4 = parse_pinyin_stream("qi'e");
        assert_eq!(p4[0].iter().map(|t| t.text.as_str()).collect::<Vec<_>>(), vec!["qi", "e"]);

        let p5 = parse_pinyin_stream("fangan");
        let forms: Vec<Vec<&str>> = p5
            .iter()
            .map(|v| v.iter().map(|t| t.text.as_str()).collect())
            .collect();
        assert!(forms.contains(&vec!["fang", "an"]));
        assert!(forms.contains(&vec!["fan", "gan"]));

        let p6 = parse_pinyin_stream("zhu4yin1");
        assert_eq!(p6[0].len(), 2);
        assert_eq!(p6[0][0].text, "zhu");
        assert_eq!(p6[0][0].tone, Some(4));
        assert_eq!(p6[0][1].text, "yin");
        assert_eq!(p6[0][1].tone, Some(1));
    }

    #[test]
    fn test_diacritic_roundtrip() {
        assert_eq!(format_pinyin_diacritic("xiang", 1), "xiāng");
        assert_eq!(format_pinyin_diacritic("gang", 3), "gǎng");
        assert_eq!(format_pinyin_diacritic("lv", 4), "lǜ");
        assert_eq!(format_pinyin_diacritic("lve", 4), "lüè");
        assert_eq!(format_pinyin_diacritic("nv", 3), "nǚ");
        assert_eq!(format_pinyin_diacritic("liu", 2), "liú");
        assert_eq!(format_pinyin_diacritic("gui", 4), "guì");
        assert_eq!(format_pinyin_diacritic("zhe", 5), "zhe");

        assert_eq!(parse_pinyin_syllable_diacritic("lǜ", true), Some(("lv", Some(4))));
        assert_eq!(parse_pinyin_syllable_diacritic("lüè", true), Some(("lve", Some(4))));
        assert_eq!(parse_pinyin_syllable_diacritic("nǚ", true), Some(("nv", Some(3))));
        assert_eq!(parse_pinyin_syllable_diacritic("lā", true), Some(("la", Some(1))));
        assert_eq!(parse_pinyin_syllable_diacritic("jī", true), Some(("ji", Some(1))));
        assert_eq!(parse_pinyin_syllable_diacritic("zhe", true), Some(("zhe", Some(5))));
    }

    #[test]
    fn test_bopomofo_to_canonical_pinyin() {
        let lv4 = BopomofoSyllable::from_composed_string("ㄌㄩˋ");
        assert_eq!(bopomofo_syllable_to_canonical_pinyin(lv4), Some(("lv", 4)));
        let lve4 = BopomofoSyllable::from_composed_string("ㄌㄩㄝˋ");
        assert_eq!(bopomofo_syllable_to_canonical_pinyin(lve4), Some(("lve", 4)));
        let nve4 = BopomofoSyllable::from_composed_string("ㄋㄩㄝˋ");
        assert_eq!(bopomofo_syllable_to_canonical_pinyin(nve4), Some(("nve", 4)));
        let xiang1 = BopomofoSyllable::from_composed_string("ㄒㄧㄤ");
        assert_eq!(bopomofo_syllable_to_canonical_pinyin(xiang1), Some(("xiang", 1)));
        let zhe5 = BopomofoSyllable::from_composed_string("ㄓㄜ˙");
        assert_eq!(bopomofo_syllable_to_canonical_pinyin(zhe5), Some(("zhe", 5)));
    }
}
