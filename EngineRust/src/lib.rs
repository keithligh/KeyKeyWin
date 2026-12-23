//! KeyKeyWin 2026 Pure-Rust Linguistic Engine.
//!
//! Zero external crates: uses Rust `std`, Windows 11 inbox `winsqlite3.dll`
//! (`extern "system"`), and Win32 `CreateFileMappingW` / `MapViewOfFile`
//! zero-copy shared memory-mapped lexicons (`KeyKeyLexicon.klm`).

pub mod cantonese;
pub mod cin;
pub mod engine;
pub mod ffi;
pub mod hkscs;
pub mod klm;
pub mod mandarin;
pub mod pinyin;
pub mod plist;
pub mod tc2sc;
pub mod user_db;
pub mod viterbi;
#[cfg(windows)]
pub mod win_ffi;
