using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Windows.Forms;

namespace KeyKeyPreferences
{
    public sealed class CinTableInfo
    {
        public string FilePath { get; set; }
        public string FileName { get; set; }
        public string ModuleId { get; set; }
        public string EName { get; set; }
        public string CName { get; set; }
        public string TCName { get; set; }
        public string SCName { get; set; }
        public int KeynameCount { get; set; }
        public int EntryCount { get; set; }
        public bool IsBuiltIn { get; set; }
        public bool? AutoCompose { get; set; }
        public int? MaxKeystroke { get; set; }
        public int CangjieRadicalMatchCount { get; set; }
        public int MaxObservedKeyLength { get; set; }

        public string GetLocalizedName(string uiLang)
        {
            string norm = WinFormsDpiHelper.NormalizeUiLanguage(uiLang);
            if (norm == "zh-HK")
            {
                if (!string.IsNullOrEmpty(TCName)) return TCName;
                if (!string.IsNullOrEmpty(CName)) return CName;
            }
            else if (norm == "zh-CN")
            {
                if (!string.IsNullOrEmpty(SCName)) return SCName;
                if (!string.IsNullOrEmpty(CName)) return CName;
            }

            if (!string.IsNullOrEmpty(EName)) return EName;
            if (!string.IsNullOrEmpty(CName)) return CName;
            if (!string.IsNullOrEmpty(TCName)) return TCName;
            if (!string.IsNullOrEmpty(SCName)) return SCName;

            if (!string.IsNullOrEmpty(FileName))
            {
                string stem = Path.GetFileNameWithoutExtension(FileName);
                if (!string.IsNullOrEmpty(stem)) return stem;
            }
            return ModuleId ?? string.Empty;
        }
    }

    public static class CinHelper
    {
        private static readonly Dictionary<string, string> CanonicalCangjieRadicals =
            new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
            {
                { "a", "日" }, { "b", "月" }, { "c", "金" }, { "d", "木" },
                { "e", "水" }, { "f", "火" }, { "g", "土" }, { "h", "竹" },
                { "i", "戈" }, { "j", "十" }, { "k", "大" }, { "l", "中" },
                { "m", "一" }, { "n", "弓" }, { "o", "人" }, { "p", "心" },
                { "q", "手" }, { "r", "口" }, { "s", "尸" }, { "t", "廿" },
                { "u", "山" }, { "v", "女" }, { "w", "田" }, { "y", "卜" }
            };

        public static bool IsBuiltInCangjieOrQuickModule(string moduleId)
        {
            if (string.IsNullOrEmpty(moduleId)) return false;
            return string.Equals(moduleId, "Generic-cj-cin", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(moduleId, "Generic-simplex-cin", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(moduleId, "Generic-cj5-hk-cin", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(moduleId, "Generic-simplex5-hk-cin", StringComparison.OrdinalIgnoreCase);
        }

        public static bool IsCangjieLikeCin(string moduleId, CinTableInfo info)
        {
            string id = moduleId ?? string.Empty;
            string lower = id.ToLowerInvariant();
            if (lower == "generic-relaxhk-cin" || lower == "generic-newyale-cin" || lower == "generic-stroke5-cin")
            {
                return false;
            }
            string[] names = new[]
            {
                id,
                info != null ? info.FileName : null,
                info != null ? info.EName : null,
                info != null ? info.CName : null,
                info != null ? info.TCName : null,
                info != null ? info.SCName : null
            };
            for (int i = 0; i < names.Length; ++i)
            {
                string n = names[i];
                if (string.IsNullOrEmpty(n)) continue;
                string nl = n.ToLowerInvariant();
                if (nl.Contains("simplex") || nl.Contains("quick") ||
                    n.Contains("速成") || n.Contains("簡易") || n.Contains("简易"))
                {
                    return false;
                }
            }
            if (lower.Contains("cj") && lower.EndsWith("cin"))
            {
                return true;
            }
            for (int i = 0; i < names.Length; ++i)
            {
                string n = names[i];
                if (string.IsNullOrEmpty(n)) continue;
                string nl = n.ToLowerInvariant();
                if (nl.Contains("cangjie") || nl.Contains("chajei") || nl.Contains("changjie") ||
                    n.Contains("倉頡") || n.Contains("仓颉"))
                {
                    return true;
                }
            }
            if (info != null && info.CangjieRadicalMatchCount >= 20)
            {
                int maxLen = info.MaxKeystroke.HasValue
                    ? info.MaxKeystroke.Value
                    : (info.MaxObservedKeyLength > 0 ? info.MaxObservedKeyLength : 5);
                if (maxLen >= 3)
                {
                    return true;
                }
            }
            return false;
        }

        public static string ModuleIdFromFileName(string fileName)
        {
            string clean = Path.GetFileName(fileName ?? string.Empty);
            return "Generic-" + clean.Replace('.', '-');
        }

        private static string T(string uiLang, string zhHk, string zhCn, string en)
        {
            string norm = WinFormsDpiHelper.NormalizeUiLanguage(uiLang);
            if (norm == "en") return en;
            if (norm == "zh-CN") return zhCn;
            return zhHk;
        }

        private static bool DecodeCinBytes(byte[] bytes, out string text, out string error)
        {
            return TryDecodeTraditionalTextBytes(bytes, out text, out error);
        }

        public static bool TryDecodeTraditionalTextBytes(byte[] bytes, out string text, out string error)
        {
            text = null;
            error = null;
            if (bytes == null || bytes.Length == 0)
            {
                error = "The text file is empty.";
                return false;
            }

            // 1. UTF-8 BOM
            if (bytes.Length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
            {
                if (HasNulByte(bytes, 3))
                {
                    error = "Binary NUL byte detected in UTF-8 file.";
                    return false;
                }
                try
                {
                    text = new UTF8Encoding(false, true).GetString(bytes, 3, bytes.Length - 3);
                    return true;
                }
                catch (DecoderFallbackException)
                {
                    error = "Invalid UTF-8 byte sequence after BOM.";
                    return false;
                }
            }

            // 2. UTF-16LE BOM
            if (bytes.Length >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE)
            {
                if (bytes.Length % 2 != 0)
                {
                    error = "Truncated UTF-16LE encoding.";
                    return false;
                }
                try
                {
                    text = new UnicodeEncoding(false, true, true).GetString(bytes, 2, bytes.Length - 2);
                    if (text.IndexOf('\0') >= 0)
                    {
                        text = null;
                        error = "Binary NUL code unit detected in UTF-16LE file.";
                        return false;
                    }
                    return true;
                }
                catch (DecoderFallbackException)
                {
                    error = "Invalid UTF-16LE encoding.";
                    return false;
                }
            }

            // 3. UTF-16BE BOM
            if (bytes.Length >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF)
            {
                if (bytes.Length % 2 != 0)
                {
                    error = "Truncated UTF-16BE encoding.";
                    return false;
                }
                try
                {
                    text = new UnicodeEncoding(true, true, true).GetString(bytes, 2, bytes.Length - 2);
                    if (text.IndexOf('\0') >= 0)
                    {
                        text = null;
                        error = "Binary NUL code unit detected in UTF-16BE file.";
                        return false;
                    }
                    return true;
                }
                catch (DecoderFallbackException)
                {
                    error = "Invalid UTF-16BE encoding.";
                    return false;
                }
            }

            // Reject raw binary NUL bytes
            if (HasNulByte(bytes, 0))
            {
                error = "Binary NUL byte detected; file is not a valid plain-text file.";
                return false;
            }

            // 4. Strict UTF-8 without BOM
            try
            {
                text = new UTF8Encoding(false, true).GetString(bytes);
                return true;
            }
            catch (DecoderFallbackException)
            {
            }

            // 5. Strict Traditional Chinese Big5 / CP950 / HKSCS fallback
            try
            {
                Encoding cp950 = Encoding.GetEncoding(950, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);
                text = cp950.GetString(bytes);
                return true;
            }
            catch (Exception)
            {
                error = "Unsupported or corrupt text encoding (expected UTF-8, UTF-16, or Big5/CP950).";
                return false;
            }
        }

        private static void SplitKeyValue(string line, out string first, out string rest)
        {
            int idx = -1;
            for (int i = 0; i < line.Length; ++i)
            {
                if (line[i] == ' ' || line[i] == '\t')
                {
                    idx = i;
                    break;
                }
            }
            if (idx < 0)
            {
                first = line;
                rest = string.Empty;
            }
            else
            {
                first = line.Substring(0, idx);
                rest = line.Substring(idx + 1).Trim();
            }
        }

        private static bool HasNulByte(byte[] bytes, int startIndex)
        {
            for (int i = startIndex; i < bytes.Length; ++i)
            {
                if (bytes[i] == 0)
                {
                    return true;
                }
            }
            return false;
        }

        private static CinTableInfo CreateEmptyCinInfo(string sourcePath)
        {
            string fileName = Path.GetFileName(sourcePath);
            return new CinTableInfo
            {
                FilePath = sourcePath,
                FileName = fileName,
                ModuleId = ModuleIdFromFileName(fileName),
                EName = string.Empty,
                CName = string.Empty,
                TCName = string.Empty,
                SCName = string.Empty,
                KeynameCount = 0,
                EntryCount = 0
            };
        }

        private static void ProcessCinLine(string rawLine, ref int section, HashSet<string> keynameKeys, CinTableInfo parsed)
        {
            if (rawLine.Length > 0 && rawLine[0] == '\uFEFF')
            {
                rawLine = rawLine.Substring(1);
            }

            if (section == 0)
            {
                string line = rawLine.Trim();
                if (line.Length == 0 || line[0] == '#') return;

                string first;
                string rest;
                SplitKeyValue(line, out first, out rest);
                if (string.Equals(first, "%keyname", StringComparison.OrdinalIgnoreCase))
                {
                    if (string.Equals(rest, "begin", StringComparison.OrdinalIgnoreCase)) section = 1;
                    else if (string.Equals(rest, "end", StringComparison.OrdinalIgnoreCase)) section = 0;
                    return;
                }
                if (string.Equals(first, "%chardef", StringComparison.OrdinalIgnoreCase))
                {
                    if (string.Equals(rest, "begin", StringComparison.OrdinalIgnoreCase)) section = 2;
                    else if (string.Equals(rest, "end", StringComparison.OrdinalIgnoreCase)) section = 0;
                    return;
                }
                if (first.Length > 1 && first[0] == '%')
                {
                    string val = rest.Trim('"');
                    if (string.Equals(first, "%ename", StringComparison.OrdinalIgnoreCase)) parsed.EName = val;
                    else if (string.Equals(first, "%cname", StringComparison.OrdinalIgnoreCase)) parsed.CName = val;
                    else if (string.Equals(first, "%tcname", StringComparison.OrdinalIgnoreCase)) parsed.TCName = val;
                    else if (string.Equals(first, "%scname", StringComparison.OrdinalIgnoreCase)) parsed.SCName = val;
                    else if (string.Equals(first, "%auto_compose", StringComparison.OrdinalIgnoreCase))
                    {
                        if (string.Equals(val, "true", StringComparison.OrdinalIgnoreCase) ||
                            val == "1" ||
                            string.Equals(val, "yes", StringComparison.OrdinalIgnoreCase))
                        {
                            parsed.AutoCompose = true;
                        }
                        else if (string.Equals(val, "false", StringComparison.OrdinalIgnoreCase) ||
                                 val == "0" ||
                                 string.Equals(val, "no", StringComparison.OrdinalIgnoreCase))
                        {
                            parsed.AutoCompose = false;
                        }
                    }
                    else if (string.Equals(first, "%max_keystroke", StringComparison.OrdinalIgnoreCase))
                    {
                        int mk;
                        if (int.TryParse(val, out mk) && mk >= 1 && mk <= 100)
                        {
                            parsed.MaxKeystroke = mk;
                        }
                    }
                }
                return;
            }

            string bodyLine = rawLine.TrimStart(' ', '\t');
            if (bodyLine.Length == 0) return;

            string bFirst;
            string bRest;
            SplitKeyValue(bodyLine, out bFirst, out bRest);
            if (section == 1 &&
                string.Equals(bFirst, "%keyname", StringComparison.OrdinalIgnoreCase) &&
                string.Equals(bRest, "end", StringComparison.OrdinalIgnoreCase))
            {
                section = 0;
                return;
            }
            if (section == 2 &&
                string.Equals(bFirst, "%chardef", StringComparison.OrdinalIgnoreCase) &&
                string.Equals(bRest, "end", StringComparison.OrdinalIgnoreCase))
            {
                section = 0;
                return;
            }

            if (bRest.Length == 0 || (bFirst.Length > 1 && bFirst[0] == '#')) return;
            if (section == 2 && bFirst == "#" && keynameKeys.Count > 0 && !keynameKeys.Contains("#")) return;

            if (section == 1)
            {
                if (keynameKeys.Add(bFirst))
                {
                    string expectedRad;
                    if (CanonicalCangjieRadicals.TryGetValue(bFirst, out expectedRad) &&
                        string.Equals(bRest, expectedRad, StringComparison.Ordinal))
                    {
                        parsed.CangjieRadicalMatchCount++;
                    }
                }
                parsed.KeynameCount++;
            }
            else if (section == 2)
            {
                int keyLen = bFirst.Length;
                if (keyLen > parsed.MaxObservedKeyLength)
                {
                    parsed.MaxObservedKeyLength = keyLen;
                }
                parsed.EntryCount++;
            }
        }

        private static bool TryReadCinMetadataStream(byte[] rawBytes, int offset, Encoding encoding, string sourcePath, out CinTableInfo info)
        {
            CinTableInfo parsed = CreateEmptyCinInfo(sourcePath);
            var keynameKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            int section = 0;
            using (var ms = new MemoryStream(rawBytes, offset, rawBytes.Length - offset, false))
            using (var reader = new StreamReader(ms, encoding, false, 4096, false))
            {
                string rawLine;
                while ((rawLine = reader.ReadLine()) != null)
                {
                    ProcessCinLine(rawLine, ref section, keynameKeys, parsed);
                }
            }
            info = parsed;
            return true;
        }

        public static bool TryInspectCinMetadata(string sourcePath, out CinTableInfo info, out string error)
        {
            info = null;
            error = null;

            if (string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
            {
                error = "Source .cin file does not exist.";
                return false;
            }

            string ext = Path.GetExtension(sourcePath);
            if (!string.Equals(ext, ".cin", StringComparison.OrdinalIgnoreCase))
            {
                error = "File does not have a .cin extension.";
                return false;
            }

            byte[] rawBytes;
            try
            {
                rawBytes = File.ReadAllBytes(sourcePath);
            }
            catch (Exception ex)
            {
                error = "Unable to read .cin file: " + ex.Message;
                return false;
            }

            if (rawBytes == null || rawBytes.Length == 0)
            {
                error = "The .cin file is empty.";
                return false;
            }

            CinTableInfo parsed = null;
            if (rawBytes.Length >= 3 && rawBytes[0] == 0xEF && rawBytes[1] == 0xBB && rawBytes[2] == 0xBF)
            {
                if (HasNulByte(rawBytes, 3))
                {
                    error = "Binary NUL byte detected in UTF-8 .cin file.";
                    return false;
                }
                try
                {
                    TryReadCinMetadataStream(rawBytes, 3, new UTF8Encoding(false, true), sourcePath, out parsed);
                }
                catch (DecoderFallbackException)
                {
                    error = "Invalid UTF-8 byte sequence after BOM.";
                    return false;
                }
            }
            else if (rawBytes.Length >= 2 && rawBytes[0] == 0xFF && rawBytes[1] == 0xFE && (rawBytes.Length % 2 == 0))
            {
                try
                {
                    TryReadCinMetadataStream(rawBytes, 2, new UnicodeEncoding(false, true, true), sourcePath, out parsed);
                }
                catch (DecoderFallbackException)
                {
                    error = "Invalid UTF-16LE encoding.";
                    return false;
                }
            }
            else if (rawBytes.Length >= 2 && rawBytes[0] == 0xFE && rawBytes[1] == 0xFF && (rawBytes.Length % 2 == 0))
            {
                try
                {
                    TryReadCinMetadataStream(rawBytes, 2, new UnicodeEncoding(true, true, true), sourcePath, out parsed);
                }
                catch (DecoderFallbackException)
                {
                    error = "Invalid UTF-16BE encoding.";
                    return false;
                }
            }
            else
            {
                if (HasNulByte(rawBytes, 0))
                {
                    error = "Binary NUL byte detected; file is not a valid text .cin table.";
                    return false;
                }
                bool decodedUtf8 = false;
                try
                {
                    TryReadCinMetadataStream(rawBytes, 0, new UTF8Encoding(false, true), sourcePath, out parsed);
                    decodedUtf8 = true;
                }
                catch (DecoderFallbackException)
                {
                }
                if (!decodedUtf8)
                {
                    try
                    {
                        Encoding cp950 = Encoding.GetEncoding(950, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);
                        TryReadCinMetadataStream(rawBytes, 0, cp950, sourcePath, out parsed);
                    }
                    catch (Exception)
                    {
                        error = "Unsupported or corrupt text encoding (expected UTF-8, UTF-16, or Big5/CP950).";
                        return false;
                    }
                }
            }

            if (parsed == null || parsed.EntryCount <= 0)
            {
                error = "No valid %chardef entries found in .cin table.";
                return false;
            }

            info = parsed;
            return true;
        }

        public static bool TryParseAndNormalize(string sourcePath, out CinTableInfo info, out string normalizedUtf8, out string error)
        {
            info = null;
            normalizedUtf8 = null;
            error = null;

            if (string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
            {
                error = "Source .cin file does not exist.";
                return false;
            }

            string ext = Path.GetExtension(sourcePath);
            if (!string.Equals(ext, ".cin", StringComparison.OrdinalIgnoreCase))
            {
                error = "File does not have a .cin extension.";
                return false;
            }

            byte[] rawBytes;
            try
            {
                rawBytes = File.ReadAllBytes(sourcePath);
            }
            catch (Exception ex)
            {
                error = "Unable to read .cin file: " + ex.Message;
                return false;
            }

            string decoded;
            if (!DecodeCinBytes(rawBytes, out decoded, out error))
            {
                return false;
            }

            string normalized = decoded.Replace("\r\n", "\n").Replace('\r', '\n');
            CinTableInfo parsed = CreateEmptyCinInfo(sourcePath);

            var keynameKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            int section = 0; // 0 = Header, 1 = Keyname, 2 = Chardef
            string[] lines = normalized.Split('\n');
            for (int i = 0; i < lines.Length; ++i)
            {
                ProcessCinLine(lines[i], ref section, keynameKeys, parsed);
            }

            if (parsed.EntryCount <= 0)
            {
                error = "No valid %chardef entries found in .cin table.";
                return false;
            }

            info = parsed;
            normalizedUtf8 = normalized;
            return true;
        }

        public static List<CinTableInfo> DiscoverInstalledGenericCins(string userDir)
        {
            var result = new List<CinTableInfo>();
            if (string.IsNullOrWhiteSpace(userDir)) return result;

            string genericDir = Path.Combine(userDir, "DataTables", "Generic");
            if (!Directory.Exists(genericDir)) return result;

            string[] files = Directory.GetFiles(genericDir, "*.cin");
            Array.Sort(files, StringComparer.OrdinalIgnoreCase);
            for (int i = 0; i < files.Length; ++i)
            {
                CinTableInfo info;
                string err;
                if (TryInspectCinMetadata(files[i], out info, out err) && info != null)
                {
                    result.Add(info);
                }
            }
            return result;
        }

        public static List<CinTableInfo> GetBuiltInGenericModules()
        {
            return new List<CinTableInfo>
            {
                new CinTableInfo
                {
                    ModuleId = "Generic-NewYale-cin",
                    TCName = "新耶魯（單字碼表）",
                    SCName = "新耶鲁（单字码表）",
                    EName = "NewYale (Single-Char Table)",
                    IsBuiltIn = true
                },
                new CinTableInfo
                {
                    ModuleId = "Generic-Relaxhk-cin",
                    TCName = "鬆馳耶魯",
                    SCName = "松驰耶鲁",
                    EName = "RelaxHK Cantonese (鬆馳耶魯)",
                    IsBuiltIn = true
                },
                new CinTableInfo
                {
                    ModuleId = "Generic-simplex-cin",
                    TCName = "速成三代",
                    SCName = "速成三代",
                    EName = "Quick 3",
                    IsBuiltIn = true
                },
                new CinTableInfo
                {
                    ModuleId = "Generic-cj-cin",
                    TCName = "倉頡三代",
                    SCName = "仓颉三代",
                    EName = "Cangjie 3",
                    IsBuiltIn = true
                },
                new CinTableInfo
                {
                    ModuleId = "Generic-simplex5-hk-cin",
                    TCName = "速成五代（香港）",
                    SCName = "速成五代（香港）",
                    EName = "Quick 5 (HK)",
                    IsBuiltIn = true
                },
                new CinTableInfo
                {
                    ModuleId = "Generic-cj5-hk-cin",
                    TCName = "倉頡五代（香港）",
                    SCName = "仓颉五代（香港）",
                    EName = "Cangjie 5 (HK)",
                    IsBuiltIn = true
                },
                new CinTableInfo
                {
                    ModuleId = "Generic-stroke5-cin",
                    TCName = "五筆畫",
                    SCName = "五笔画",
                    EName = "5-Stroke",
                    IsBuiltIn = true
                }
            };
        }

        public static bool IsBuiltInGenericModule(string moduleId)
        {
            if (string.IsNullOrWhiteSpace(moduleId)) return false;
            List<CinTableInfo> builtIns = GetBuiltInGenericModules();
            for (int i = 0; i < builtIns.Count; ++i)
            {
                if (string.Equals(builtIns[i].ModuleId, moduleId, StringComparison.OrdinalIgnoreCase))
                    return true;
            }
            return false;
        }

        public static PlistDocument CreateDefaultGenericPlist(string userDir, string moduleId, CinTableInfo parsedInfo = null)
        {
            var doc = new PlistDocument();
            SeedMissingGenericDefaults(doc, userDir, moduleId, parsedInfo);
            return doc;
        }

        public static PlistDocument LoadOrCreateDefaultGenericPlist(string userDir, string moduleId, CinTableInfo parsedInfo = null)
        {
            string path = PlistStore.PathForModule(userDir, moduleId);
            PlistDocument doc = PlistStore.Load(path);
            SeedMissingGenericDefaults(doc, userDir, moduleId, parsedInfo);
            return doc;
        }

        private static void SeedMissingGenericDefaults(PlistDocument doc, string userDir, string moduleId, CinTableInfo parsedInfo)
        {
            if (doc == null) return;
            string lower = (moduleId ?? string.Empty).ToLowerInvariant();

            string defMaxLen = "20";
            bool defCommitAtMax = false;
            bool defDynamicFreq = true;
            bool defClearOnError = false;
            bool defAutoCompose = false;
            bool defSpaceFirst = false;
            bool defSendFirstOnePage = false;
            string defMatchOne = "?";
            string defMatchMore = "*";
            bool seedCangjieExtras = false;
            bool isStroke5 = (lower == "generic-stroke5-cin");

            CinTableInfo effectiveInfo = parsedInfo;
            if (effectiveInfo == null && !string.IsNullOrWhiteSpace(userDir) && !IsBuiltInGenericModule(moduleId))
            {
                List<CinTableInfo> installed = DiscoverInstalledGenericCins(userDir);
                for (int i = 0; i < installed.Count; ++i)
                {
                    if (string.Equals(installed[i].ModuleId, moduleId, StringComparison.OrdinalIgnoreCase))
                    {
                        effectiveInfo = installed[i];
                        break;
                    }
                }
            }

            if (lower == "generic-relaxhk-cin")
            {
                defMaxLen = "20";
                defCommitAtMax = false;
                defDynamicFreq = true;
                defClearOnError = false;
                defAutoCompose = true;
                defSpaceFirst = false;
                defMatchOne = "?";
                defMatchMore = "*";
            }
            else if (lower == "generic-newyale-cin")
            {
                defMaxLen = "12";
                defCommitAtMax = false;
                defDynamicFreq = true;
                defClearOnError = false;
                defAutoCompose = true;
                defSpaceFirst = false;
                defMatchOne = "?";
                defMatchMore = "*";
            }
            else if (lower == "generic-simplex5-hk-cin")
            {
                defMaxLen = "2";
                defCommitAtMax = true;
                defDynamicFreq = true;
                defClearOnError = true;
                defAutoCompose = false;
                defMatchOne = string.Empty;
                defMatchMore = string.Empty;
                seedCangjieExtras = true;
            }
            else if (lower == "generic-stroke5-cin")
            {
                defMaxLen = "24";
                defCommitAtMax = false;
                defDynamicFreq = true;
                defClearOnError = false;
                defAutoCompose = true;
                defMatchOne = "?";
                defMatchMore = "*";
            }
            else if (IsCangjieLikeCin(moduleId, effectiveInfo))
            {
                defMaxLen = (effectiveInfo != null && effectiveInfo.MaxKeystroke.HasValue)
                    ? effectiveInfo.MaxKeystroke.Value.ToString()
                    : "5";
                defCommitAtMax = false;
                defDynamicFreq = false;
                defAutoCompose = (effectiveInfo != null && effectiveInfo.AutoCompose.HasValue)
                    ? effectiveInfo.AutoCompose.Value
                    : false;
                defClearOnError = !defAutoCompose;
                defSendFirstOnePage = true;
                defMatchOne = "?";
                defMatchMore = "*";
                seedCangjieExtras = true;
            }
            else if (lower.Contains("simplex") && lower.EndsWith("cin"))
            {
                defMaxLen = "2";
                defCommitAtMax = true;
                defDynamicFreq = false;
                defClearOnError = true;
                defAutoCompose = false;
                defMatchOne = string.Empty;
                defMatchMore = string.Empty;
                seedCangjieExtras = true;
            }
            else
            {
                defMaxLen = (effectiveInfo != null && effectiveInfo.MaxKeystroke.HasValue)
                    ? effectiveInfo.MaxKeystroke.Value.ToString()
                    : "20";
                defAutoCompose = (effectiveInfo != null && effectiveInfo.AutoCompose.HasValue)
                    ? effectiveInfo.AutoCompose.Value
                    : false;
                defClearOnError = false;
            }

            if (!doc.Strings.ContainsKey("MaximumRadicalLength")) doc.SetString("MaximumRadicalLength", defMaxLen);
            if (!doc.Strings.ContainsKey("ShouldCommitAtMaximumRadicalLength")) doc.SetBool("ShouldCommitAtMaximumRadicalLength", defCommitAtMax);
            if (!doc.Strings.ContainsKey("UseDynamicFrequency")) doc.SetBool("UseDynamicFrequency", defDynamicFreq);
            if (!doc.Strings.ContainsKey("ClearReadingBufferAtCompositionError")) doc.SetBool("ClearReadingBufferAtCompositionError", defClearOnError);
            if (!doc.Strings.ContainsKey("ComposeWhileTyping")) doc.SetBool("ComposeWhileTyping", defAutoCompose);
            if (!doc.Strings.ContainsKey("UseSpaceAsFirstCandidateSelectionKey")) doc.SetBool("UseSpaceAsFirstCandidateSelectionKey", defSpaceFirst);
            if (!doc.Strings.ContainsKey("ShiftKeyAlwaysCommitUppercaseCharacters")) doc.SetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
            if (defSendFirstOnePage && !doc.Strings.ContainsKey("SendFirstCandidateWithSpaceWithOnePageList")) doc.SetBool("SendFirstCandidateWithSpaceWithOnePageList", true);
            if (!doc.Strings.ContainsKey("MatchOneChar")) doc.SetString("MatchOneChar", defMatchOne);
            if (!doc.Strings.ContainsKey("MatchZeroOrMoreChar")) doc.SetString("MatchZeroOrMoreChar", defMatchMore);
            if (seedCangjieExtras)
            {
                if (!doc.Strings.ContainsKey("UseOverrideTable")) doc.SetString("UseOverrideTable", string.Empty);
                if (!doc.Strings.ContainsKey("UseCharactersSupportedByEncoding"))
                {
                    doc.SetString(
                        "UseCharactersSupportedByEncoding",
                        IsBuiltInCangjieOrQuickModule(moduleId) ? "BIG5-HKSCS" : string.Empty);
                }
            }
            if (isStroke5)
            {
                if (!doc.Strings.ContainsKey("UseNumpadStrokeKeys"))
                {
                    doc.SetBool("UseNumpadStrokeKeys", false);
                }
                if (!doc.Strings.ContainsKey("UseUiojklStrokeKeys"))
                {
                    doc.SetBool("UseUiojklStrokeKeys", false);
                }
            }
        }

        private static bool CommitInstalledCin(string userDir, CinTableInfo info, string normalizedUtf8, out string error)
        {
            error = null;
            try
            {
                string destDir = Path.Combine(userDir, "DataTables", "Generic");
                Directory.CreateDirectory(destDir);
                string destPath = Path.Combine(destDir, info.FileName);

                // Atomically write UTF-8 via extension-preserving sibling temp inside DataTables\Generic
                // so NTFS inherits the folder's AppContainer RX DACL and concurrent TSF readers never
                // observe a half-written .cin file.
                PlistStore.WriteTextAtomic(destPath, normalizedUtf8);
                info.FilePath = destPath;

                // Ensure the newly installed module is not suppressed in ModulesSuppressedFromUI.
                string generalPath = PlistStore.PathForModule(userDir);
                PlistDocument generalDoc = PlistStore.Load(generalPath);
                List<string> suppressed = generalDoc.GetArray("ModulesSuppressedFromUI");
                if (suppressed.RemoveAll(x => string.Equals(x, info.ModuleId, StringComparison.OrdinalIgnoreCase)) > 0)
                {
                    generalDoc.SetArray("ModulesSuppressedFromUI", suppressed);
                    PlistStore.SaveAtomic(generalPath, generalDoc);
                }

                // Seed default per-module Generic plist if it does not yet exist.
                string modPlistPath = PlistStore.PathForModule(userDir, info.ModuleId);
                if (!File.Exists(modPlistPath))
                {
                    PlistDocument modDoc = LoadOrCreateDefaultGenericPlist(userDir, info.ModuleId, info);
                    PlistStore.SaveAtomic(modPlistPath, modDoc);
                }

                PlistStore.SignalConfigReload(userDir);
                return true;
            }
            catch (Exception ex)
            {
                error = ex.Message;
                return false;
            }
        }

        public static bool InstallCinHeadless(string userDir, string sourcePath, out CinTableInfo installed, out string error)
        {
            installed = null;
            string normalized;
            CinTableInfo parsed;
            if (!TryParseAndNormalize(sourcePath, out parsed, out normalized, out error))
            {
                return false;
            }
            if (!CommitInstalledCin(userDir, parsed, normalized, out error))
            {
                return false;
            }
            installed = parsed;
            return true;
        }

        public static bool InstallCinInteractive(IWin32Window owner, string userDir, string sourcePath, string uiLang, bool confirmNewInstall, out CinTableInfo installed)
        {
            installed = null;
            string caption = "KeyKey";

            CinTableInfo parsed;
            string normalized;
            string parseErr;
            if (!TryParseAndNormalize(sourcePath, out parsed, out normalized, out parseErr))
            {
                string msg = T(
                    uiLang,
                    "無法安裝 .cin 輸入法表格：\n" + parseErr,
                    "无法安装 .cin 输入法表格：\n" + parseErr,
                    "Unable to install .cin Input Method Table:\n" + parseErr);
                MessageBox.Show(owner, msg, caption, MessageBoxButtons.OK, MessageBoxIcon.Error);
                return false;
            }

            string destDir = Path.Combine(userDir, "DataTables", "Generic");
            string destPath = Path.Combine(destDir, parsed.FileName);
            string displayName = parsed.GetLocalizedName(uiLang);

            bool sameFile = false;
            try
            {
                sameFile = string.Equals(Path.GetFullPath(sourcePath), Path.GetFullPath(destPath), StringComparison.OrdinalIgnoreCase);
            }
            catch
            {
            }

            if (sameFile)
            {
                installed = parsed;
                return true;
            }

            if (File.Exists(destPath))
            {
                string overwritePrompt = T(
                    uiLang,
                    "您之前便已經安裝過名為「" + parsed.FileName + "」的輸入法表格了，您想要刪除舊的版本，安裝新的嗎？",
                    "您之前便已经安装过名为‘" + parsed.FileName + "’的输入法表格了，您想要删除旧的版本，安装新的吗？",
                    "The Input Method Table " + parsed.FileName + " already exists.\n\nDo you want to delete the existing one and install the new one?");
                DialogResult dr = MessageBox.Show(owner, overwritePrompt, caption, MessageBoxButtons.YesNo, MessageBoxIcon.Question);
                if (dr != DialogResult.Yes)
                {
                    if (confirmNewInstall)
                    {
                        MessageBox.Show(
                            owner,
                            T(uiLang, "安裝已取消。", "安装已取消。", "Installation canceled."),
                            caption,
                            MessageBoxButtons.OK,
                            MessageBoxIcon.Information);
                    }
                    return false;
                }
            }
            else if (confirmNewInstall)
            {
                string confirmPrompt = T(
                    uiLang,
                    "您確定要安裝「" + displayName + " (" + parsed.FileName + ")」這個輸入法表格嗎？",
                    "您确定要安装‘" + displayName + " (" + parsed.FileName + ")’这个输入法表格吗？",
                    "Do you really want to install the Input Method \"" + displayName + " (" + parsed.FileName + ")\"?");
                DialogResult dr = MessageBox.Show(owner, confirmPrompt, caption, MessageBoxButtons.YesNo, MessageBoxIcon.Question);
                if (dr != DialogResult.Yes)
                {
                    MessageBox.Show(
                        owner,
                        T(uiLang, "安裝已取消。", "安装已取消。", "Installation canceled."),
                        caption,
                        MessageBoxButtons.OK,
                        MessageBoxIcon.Information);
                    return false;
                }
            }

            string commitErr;
            if (!CommitInstalledCin(userDir, parsed, normalized, out commitErr))
            {
                string failMsg = T(
                    uiLang,
                    "安裝失敗！\n" + commitErr,
                    "安装失败！\n" + commitErr,
                    "Failed to install Input Method.\n" + commitErr);
                MessageBox.Show(owner, failMsg, caption, MessageBoxButtons.OK, MessageBoxIcon.Error);
                return false;
            }

            installed = parsed;
            if (confirmNewInstall)
            {
                MessageBox.Show(
                    owner,
                    T(uiLang, "安裝完成！", "安装完成！", "Done!"),
                    caption,
                    MessageBoxButtons.OK,
                    MessageBoxIcon.Information);
            }
            return true;
        }

        public static bool HasUserInstalledCinFile(string userDir, string moduleId)
        {
            if (string.IsNullOrWhiteSpace(userDir) || string.IsNullOrWhiteSpace(moduleId))
                return false;
            string genericDir = Path.Combine(userDir, "DataTables", "Generic");
            if (!Directory.Exists(genericDir))
                return false;
            string[] files = Directory.GetFiles(genericDir, "*.cin");
            for (int i = 0; i < files.Length; ++i)
            {
                string id = ModuleIdFromFileName(Path.GetFileName(files[i]));
                if (string.Equals(id, moduleId, StringComparison.OrdinalIgnoreCase))
                    return true;
            }
            return false;
        }

        public static bool RemoveInstalledCin(string userDir, string moduleId)
        {
            if (string.IsNullOrWhiteSpace(userDir) || string.IsNullOrWhiteSpace(moduleId))
                return false;
            bool isBuiltIn = IsBuiltInGenericModule(moduleId);

            bool removedAny = false;
            string genericDir = Path.Combine(userDir, "DataTables", "Generic");
            if (Directory.Exists(genericDir))
            {
                string[] files = Directory.GetFiles(genericDir, "*.cin");
                for (int i = 0; i < files.Length; ++i)
                {
                    string id = ModuleIdFromFileName(Path.GetFileName(files[i]));
                    if (string.Equals(id, moduleId, StringComparison.OrdinalIgnoreCase))
                    {
                        try
                        {
                            File.Delete(files[i]);
                            removedAny = true;
                        }
                        catch (Exception ex)
                        {
                            Console.Error.WriteLine("[KeyKeyPreferences] Failed to delete .cin file: " + ex.Message);
                            return false;
                        }
                    }
                }
            }

            if (isBuiltIn)
            {
                // Removing a user override .cin restores the built-in module underneath; keep general IM config intact.
                if (removedAny)
                {
                    PlistStore.SignalConfigReload(userDir);
                }
                return removedAny;
            }

            string modPlist = PlistStore.PathForModule(userDir, moduleId);
            if (File.Exists(modPlist))
            {
                try { File.Delete(modPlist); } catch { }
            }

            string generalPath = PlistStore.PathForModule(userDir);
            PlistDocument generalDoc = PlistStore.Load(generalPath);
            bool generalDirty = false;

            List<string> suppressed = generalDoc.GetArray("ModulesSuppressedFromUI");
            if (suppressed.RemoveAll(x => string.Equals(x, moduleId, StringComparison.OrdinalIgnoreCase)) > 0)
            {
                generalDoc.SetArray("ModulesSuppressedFromUI", suppressed);
                generalDirty = true;
            }

            List<string> around = generalDoc.GetArray("ActivatedAroundFilters");
            string revId = "ReverseLookup-" + moduleId;
            if (around.RemoveAll(x => string.Equals(x, revId, StringComparison.OrdinalIgnoreCase)) > 0)
            {
                generalDoc.SetArray("ActivatedAroundFilters", around);
                generalDirty = true;
            }

            string currentPrimary = generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod);
            if (string.Equals(currentPrimary, moduleId, StringComparison.OrdinalIgnoreCase))
            {
                string fallback = PickFirstRemainingEnabledModule(userDir, suppressed);
                if (suppressed.RemoveAll(x => string.Equals(x, fallback, StringComparison.OrdinalIgnoreCase)) > 0)
                {
                    generalDoc.SetArray("ModulesSuppressedFromUI", suppressed);
                }
                generalDoc.SetString("PrimaryInputMethod", fallback);
                generalDirty = true;
            }

            if (generalDirty)
            {
                PlistStore.SaveAtomic(generalPath, generalDoc);
            }
            if (removedAny || generalDirty)
            {
                PlistStore.SignalConfigReload(userDir);
            }
            return removedAny;
        }

        public static readonly string[] BuiltInOrderedModuleIds = new[]
        {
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
            "TraditionalMandarin"
        };

        private static string PickFirstRemainingEnabledModule(string userDir, List<string> suppressed)
        {
            var candidates = new List<string>(BuiltInOrderedModuleIds);
            List<CinTableInfo> remainingCins = DiscoverInstalledGenericCins(userDir);
            for (int i = 0; i < remainingCins.Count; ++i)
            {
                candidates.Add(remainingCins[i].ModuleId);
            }
            var supSet = new HashSet<string>(suppressed, StringComparer.OrdinalIgnoreCase);
            for (int i = 0; i < candidates.Count; ++i)
            {
                string id = candidates[i];
                bool isSup = supSet.Contains(id) ||
                             (id == "TraditionalMandarin" && supSet.Contains("TraditionalMandarins"));
                if (!isSup)
                {
                    return id;
                }
            }
            return PlistStore.DefaultPrimaryInputMethod;
        }
    }
}
