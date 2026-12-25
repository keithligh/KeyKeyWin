using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Xml;

namespace KeyKeyPreferences
{
    public sealed class PlistDocument
    {
        public Dictionary<string, string> Strings { get; private set; }
        public Dictionary<string, List<string>> Arrays { get; private set; }

        public PlistDocument()
        {
            Strings = new Dictionary<string, string>(StringComparer.Ordinal);
            Arrays = new Dictionary<string, List<string>>(StringComparer.Ordinal);
        }

        public string GetString(string key, string defaultValue = "")
        {
            string val;
            return Strings.TryGetValue(key, out val) ? val : defaultValue;
        }

        public bool GetBool(string key, bool defaultValue = false)
        {
            string val;
            if (!Strings.TryGetValue(key, out val))
                return defaultValue;
            return string.Equals(val, "true", StringComparison.OrdinalIgnoreCase) || val == "1";
        }

        public int GetInt(string key, int defaultValue)
        {
            string val;
            int parsed;
            if (Strings.TryGetValue(key, out val) && int.TryParse(val, out parsed))
                return parsed;
            return defaultValue;
        }

        public void SetString(string key, string value)
        {
            Arrays.Remove(key);
            Strings[key] = value ?? string.Empty;
        }

        public void SetBool(string key, bool value)
        {
            SetString(key, value ? "true" : "false");
        }

        public List<string> GetArray(string key)
        {
            List<string> list;
            if (Arrays.TryGetValue(key, out list))
                return new List<string>(list);
            return new List<string>();
        }

        public void SetArray(string key, IEnumerable<string> values)
        {
            Strings.Remove(key);
            var clean = new List<string>();
            if (values != null)
            {
                foreach (var v in values)
                {
                    if (!string.IsNullOrWhiteSpace(v) && !clean.Contains(v))
                        clean.Add(v.Trim());
                }
            }
            Arrays[key] = clean;
        }
    }

    public sealed class CannedCategoryEntry
    {
        public string Name;
        public bool IsButtonList;
        public List<string> Items;
        public bool IsBuiltIn;
        public string DisplayPrefix;

        public CannedCategoryEntry(string name, bool isButtonList, IEnumerable<string> items = null)
        {
            Name = name ?? string.Empty;
            IsButtonList = isButtonList;
            Items = new List<string>();
            if (items != null)
            {
                foreach (string s in items)
                {
                    if (!string.IsNullOrEmpty(s))
                        Items.Add(s);
                }
            }
        }

        public override string ToString()
        {
            return string.IsNullOrEmpty(DisplayPrefix) ? Name : (DisplayPrefix + Name);
        }
    }

    public static class PlistStore
    {
        public const string VendorId = "com.keykeywin.KeyKey";
        public const string DefaultPrimaryInputMethod = "SmartCantonese";
        public const string ReloadEventName = @"Local\KeyKeyWinConfigReloadEvent";
        public const string ReloadGenMarkerFileName = ".keykey_reload_gen";
        private static int s_reloadGenPadSeq = 0;

        private const uint MOVEFILE_REPLACE_EXISTING = 0x00000001;
        private const uint MOVEFILE_WRITE_THROUGH = 0x00000008;

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool MoveFileExW(string lpExistingFileName, string lpNewFileName, uint dwFlags);

        private static void ReplaceOrMoveFileAtomic(string tmpPath, string targetPath)
        {
            if (!File.Exists(targetPath))
            {
                File.Move(tmpPath, targetPath);
                return;
            }
            try
            {
                // 4-arg File.Replace(..., ignoreMetadataErrors: true) prevents UnauthorizedAccessException
                // when replacing an elevated/Admin-owned Low-IL plist from a Medium-IL user session.
                File.Replace(tmpPath, targetPath, null, true);
            }
            catch (UnauthorizedAccessException)
            {
                if (!MoveFileExW(tmpPath, targetPath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                {
                    throw;
                }
            }
        }

        public static string ResolveUserConfigDir(string overrideDir = null)
        {
            if (!string.IsNullOrWhiteSpace(overrideDir))
            {
                Directory.CreateDirectory(overrideDir);
                return overrideDir;
            }
            string envDir = Environment.GetEnvironmentVariable("KEYKEYWIN_USER_DIR");
            if (!string.IsNullOrWhiteSpace(envDir))
            {
                Directory.CreateDirectory(envDir);
                return envDir;
            }
            string appData = WinFormsDpiHelper.ResolveCanonicalRoamingAppData();
            string dir = Path.Combine(appData, "KeyKey");
            Directory.CreateDirectory(dir);
            return dir;
        }

        public static string ResolveSystemDbPath()
        {
            string envData = Environment.GetEnvironmentVariable("KEYKEYWIN_DATA_DIR");
            if (!string.IsNullOrWhiteSpace(envData))
            {
                string klmCand = Path.Combine(envData, "Databases", "KeyKeyLexicon.klm");
                if (File.Exists(klmCand)) return klmCand;
                string dbCand = Path.Combine(envData, "Databases", "KeyKey.db");
                if (File.Exists(dbCand)) return dbCand;
            }
            string exeDir = AppDomain.CurrentDomain.BaseDirectory;
            string[] probes = new[]
            {
                Path.Combine(exeDir, "Databases", "KeyKeyLexicon.klm"),
                Path.Combine(exeDir, "..", "Databases", "KeyKeyLexicon.klm"),
                Path.Combine(exeDir, "data", "KeyKeyLexicon.klm"),
                Path.Combine(exeDir, "..", "data", "KeyKeyLexicon.klm"),
                Path.Combine(exeDir, "Databases", "KeyKey.db"),
                Path.Combine(exeDir, "..", "Databases", "KeyKey.db"),
                Path.Combine(exeDir, "data", "KeyKey.db"),
                Path.Combine(exeDir, "..", "data", "KeyKey.db"),
            };
            foreach (string p in probes)
            {
                string full = Path.GetFullPath(p);
                if (File.Exists(full)) return full;
            }
            return Path.Combine(exeDir, "Databases", "KeyKeyLexicon.klm");
        }

        public static string PathForModule(string userDir, string moduleSuffix = null)
        {
            string fileName = string.IsNullOrEmpty(moduleSuffix)
                ? VendorId + ".plist"
                : VendorId + "." + moduleSuffix + ".plist";
            return Path.Combine(userDir, fileName);
        }

        public static PlistDocument Load(string path)
        {
            var doc = new PlistDocument();
            if (!File.Exists(path))
                return doc;

            try
            {
                var settings = new XmlReaderSettings
                {
                    DtdProcessing = DtdProcessing.Ignore,
                    XmlResolver = null,
                    IgnoreComments = true,
                    IgnoreWhitespace = true
                };
                var xmlDoc = new XmlDocument { XmlResolver = null };
                using (var reader = XmlReader.Create(path, settings))
                {
                    xmlDoc.Load(reader);
                }

                XmlNode dictNode = xmlDoc.SelectSingleNode("/plist/dict");
                if (dictNode != null)
                {
                    string currentKey = null;
                    foreach (XmlNode child in dictNode.ChildNodes)
                    {
                        if (child.NodeType != XmlNodeType.Element)
                            continue;

                        if (child.Name == "key")
                        {
                            currentKey = (child.InnerText ?? string.Empty).Trim();
                        }
                        else if (child.Name == "string" && !string.IsNullOrEmpty(currentKey))
                        {
                            doc.SetString(currentKey, child.InnerText ?? string.Empty);
                            currentKey = null;
                        }
                        else if (child.Name == "array" && !string.IsNullOrEmpty(currentKey))
                        {
                            var items = new List<string>();
                            foreach (XmlNode arrChild in child.ChildNodes)
                            {
                                if (arrChild.NodeType == XmlNodeType.Element && arrChild.Name == "string")
                                {
                                    items.Add(arrChild.InnerText ?? string.Empty);
                                }
                            }
                            doc.SetArray(currentKey, items);
                            currentKey = null;
                        }
                        else if (!string.IsNullOrEmpty(currentKey))
                        {
                            currentKey = null;
                        }
                    }
                }
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("[KeyKeyPreferences] Failed to parse plist '" + path + "': " + ex.Message);
            }
            return doc;
        }

        public static void SaveAtomic(string path, PlistDocument doc)
        {
            string dir = Path.GetDirectoryName(path);
            if (!string.IsNullOrEmpty(dir))
                Directory.CreateDirectory(dir);

            string tmp = path + "." + Process.GetCurrentProcess().Id + "." + Environment.TickCount + ".tmp";
            try
            {
                var settings = new XmlWriterSettings
                {
                    Encoding = new UTF8Encoding(false),
                    Indent = true,
                    NewLineChars = "\n"
                };
                using (var writer = XmlWriter.Create(tmp, settings))
                {
                    writer.WriteStartDocument();
                    writer.WriteStartElement("plist");
                    writer.WriteAttributeString("version", "1.0");
                    writer.WriteStartElement("dict");

                    var keys = new List<string>(doc.Strings.Keys);
                    keys.AddRange(doc.Arrays.Keys);
                    keys.Sort(StringComparer.Ordinal);

                    foreach (string k in keys)
                    {
                        writer.WriteElementString("key", k);
                        if (doc.Arrays.ContainsKey(k))
                        {
                            writer.WriteStartElement("array");
                            foreach (string item in doc.Arrays[k])
                            {
                                writer.WriteElementString("string", item);
                            }
                            writer.WriteEndElement();
                        }
                        else
                        {
                            writer.WriteElementString("string", doc.Strings[k] ?? string.Empty);
                        }
                    }

                    writer.WriteEndElement(); // dict
                    writer.WriteEndElement(); // plist
                    writer.WriteEndDocument();
                }

                for (int attempt = 0; attempt <= 10; ++attempt)
                {
                    try
                    {
                        ReplaceOrMoveFileAtomic(tmp, path);
                        break;
                    }
                    catch (IOException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                    catch (UnauthorizedAccessException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                }
            }
            catch
            {
                try { if (File.Exists(tmp)) File.Delete(tmp); } catch { }
                throw;
            }
        }

        public static string PathForUserCannedMessages(string userDir)
        {
            return Path.Combine(userDir, "UserCannedMessages.plist");
        }

        public static List<CannedCategoryEntry> LoadUserCannedCategories(string userDir)
        {
            var result = new List<CannedCategoryEntry>();
            string path = PathForUserCannedMessages(userDir);
            if (!File.Exists(path))
                return result;

            try
            {
                var settings = new XmlReaderSettings
                {
                    DtdProcessing = DtdProcessing.Ignore,
                    XmlResolver = null,
                    IgnoreComments = true,
                    IgnoreWhitespace = true
                };
                var xmlDoc = new XmlDocument { XmlResolver = null };
                using (var reader = XmlReader.Create(path, settings))
                {
                    xmlDoc.Load(reader);
                }

                XmlNode rootDict = xmlDoc.SelectSingleNode("/plist/dict");
                if (rootDict == null)
                    return result;

                string curKey = null;
                foreach (XmlNode child in rootDict.ChildNodes)
                {
                    if (child.NodeType != XmlNodeType.Element)
                        continue;
                    if (child.Name == "key")
                    {
                        curKey = (child.InnerText ?? string.Empty).Trim();
                    }
                    else if (child.Name == "array" && curKey == "CannedMessages")
                    {
                        foreach (XmlNode catNode in child.ChildNodes)
                        {
                            if (catNode.NodeType != XmlNodeType.Element || catNode.Name != "dict")
                                continue;
                            string catName = string.Empty;
                            bool isBtn = false;
                            var items = new List<string>();
                            string fieldKey = null;
                            foreach (XmlNode f in catNode.ChildNodes)
                            {
                                if (f.NodeType != XmlNodeType.Element)
                                    continue;
                                if (f.Name == "key")
                                {
                                    fieldKey = (f.InnerText ?? string.Empty).Trim();
                                }
                                else if (f.Name == "string" && !string.IsNullOrEmpty(fieldKey))
                                {
                                    if (fieldKey == "Name")
                                        catName = f.InnerText ?? string.Empty;
                                    else if (fieldKey == "IsSymbolButtonList" || fieldKey == "IsButtonList")
                                        isBtn = string.Equals(f.InnerText, "true", StringComparison.OrdinalIgnoreCase);
                                    fieldKey = null;
                                }
                                else if (f.Name == "array" && (fieldKey == "Messages" || fieldKey == "Buttons"))
                                {
                                    foreach (XmlNode itemNode in f.ChildNodes)
                                    {
                                        if (itemNode.NodeType == XmlNodeType.Element && itemNode.Name == "string")
                                        {
                                            string val = itemNode.InnerText ?? string.Empty;
                                            if (!string.IsNullOrEmpty(val))
                                                items.Add(val);
                                        }
                                    }
                                    fieldKey = null;
                                }
                                else
                                {
                                    fieldKey = null;
                                }
                            }
                            if (!string.IsNullOrEmpty(catName))
                            {
                                result.Add(new CannedCategoryEntry(catName, isBtn, items));
                            }
                        }
                        curKey = null;
                    }
                    else
                    {
                        curKey = null;
                    }
                }
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("[KeyKeyPreferences] Failed to parse UserCannedMessages.plist: " + ex.Message);
            }
            return result;
        }

        public static void SaveUserCannedCategoriesAtomic(string userDir, IList<CannedCategoryEntry> categories)
        {
            string path = PathForUserCannedMessages(userDir);
            string dir = Path.GetDirectoryName(path);
            if (!string.IsNullOrEmpty(dir))
                Directory.CreateDirectory(dir);

            string tmp = path + "." + Process.GetCurrentProcess().Id + "." + Environment.TickCount + ".tmp";
            try
            {
                var settings = new XmlWriterSettings
                {
                    Encoding = new UTF8Encoding(false),
                    Indent = true,
                    NewLineChars = "\n"
                };
                using (var writer = XmlWriter.Create(tmp, settings))
                {
                    writer.WriteStartDocument();
                    writer.WriteStartElement("plist");
                    writer.WriteAttributeString("version", "1.0");
                    writer.WriteStartElement("dict");
                    writer.WriteElementString("key", "CannedMessages");
                    writer.WriteStartElement("array");

                    if (categories != null)
                    {
                        for (int i = 0; i < categories.Count; ++i)
                        {
                            CannedCategoryEntry cat = categories[i];
                            if (cat == null || cat.IsBuiltIn || string.IsNullOrWhiteSpace(cat.Name))
                                continue;
                            writer.WriteStartElement("dict");
                            writer.WriteElementString("key", "Name");
                            writer.WriteElementString("string", cat.Name.Trim());
                            writer.WriteElementString("key", "IsSymbolButtonList");
                            writer.WriteElementString("string", cat.IsButtonList ? "true" : "false");
                            writer.WriteElementString("key", "Messages");
                            writer.WriteStartElement("array");
                            if (cat.Items != null)
                            {
                                for (int j = 0; j < cat.Items.Count; ++j)
                                {
                                    if (!string.IsNullOrEmpty(cat.Items[j]))
                                        writer.WriteElementString("string", cat.Items[j]);
                                }
                            }
                            writer.WriteEndElement(); // Messages array
                            writer.WriteEndElement(); // category dict
                        }
                    }

                    writer.WriteEndElement(); // CannedMessages array
                    writer.WriteEndElement(); // root dict
                    writer.WriteEndElement(); // plist
                    writer.WriteEndDocument();
                }

                for (int attempt = 0; attempt <= 10; ++attempt)
                {
                    try
                    {
                        ReplaceOrMoveFileAtomic(tmp, path);
                        break;
                    }
                    catch (IOException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                    catch (UnauthorizedAccessException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                }
            }
            catch
            {
                try { if (File.Exists(tmp)) File.Delete(tmp); } catch { }
                throw;
            }
        }

        public const string CustomAssociatedPhrasesFileName = "CustomAssociatedPhrases.txt";
        public const int AssociatedPhraseMaxTailsPerHead = 72;
        public const int CustomAssociatedPhrasesMaxBytes = 4 * 1024 * 1024;

        public static string PathForCustomAssociatedPhrases(string userDir)
        {
            return Path.Combine(userDir, CustomAssociatedPhrasesFileName);
        }

        public static string NormalizeAssociatedPhraseMode(string raw)
        {
            string trimmed = raw != null ? raw.Trim() : string.Empty;
            return string.Equals(trimmed, "Written", StringComparison.OrdinalIgnoreCase)
                ? "Written"
                : "Cantonese";
        }

        private static bool IsCustomAssocTrimWhitespace(char ch)
        {
            return char.IsWhiteSpace(ch) || ch == '\u3000';
        }

        private static bool IsCustomAssocHeadDelimiter(char ch)
        {
            return ch == ' ' || ch == '\t' || ch == '\u3000' || ch == '=' || ch == ':' || ch == '\uFF1A' ||
                   ch == ',' || ch == '\uFF0C' || ch == '\u3001';
        }

        private static readonly char[] CustomAssocTailSeparators = new[] { ',', '\uFF0C', '\u3001', '\t', ' ', '\u3000' };

        private static int CountUnicodeScalarsStrict(string s)
        {
            if (string.IsNullOrEmpty(s)) return 0;
            int count = 0;
            for (int i = 0; i < s.Length; ++i)
            {
                char c = s[i];
                if (char.IsControl(c)) return -1;
                if (char.IsHighSurrogate(c))
                {
                    if (i + 1 >= s.Length || !char.IsLowSurrogate(s[i + 1])) return -1;
                    ++i;
                }
                else if (char.IsLowSurrogate(c))
                {
                    return -1;
                }
                ++count;
            }
            return count;
        }

        public static bool TryParseCustomAssociatedPhrasesBytes(
            byte[] bytes,
            out string normalizedUtf8,
            out int headCount,
            out int tailCount,
            out string error)
        {
            normalizedUtf8 = string.Empty;
            headCount = 0;
            tailCount = 0;
            error = null;

            if (bytes == null || bytes.Length == 0)
            {
                error = "The custom associated-phrase file is empty.";
                return false;
            }
            if (bytes.Length > CustomAssociatedPhrasesMaxBytes)
            {
                error = "The custom associated-phrase file exceeds the 4 MiB size limit.";
                return false;
            }

            string decoded;
            if (!CinHelper.TryDecodeTraditionalTextBytes(bytes, out decoded, out error))
            {
                return false;
            }

            var headOrder = new List<string>();
            var headMap = new Dictionary<string, List<string>>(StringComparer.Ordinal);
            var headSeen = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);

            int lineNum = 0;
            using (var reader = new StringReader(decoded))
            {
                string rawLine;
                while ((rawLine = reader.ReadLine()) != null)
                {
                    ++lineNum;
                    string line = lineNum == 1 ? rawLine.TrimStart('\uFEFF') : rawLine;
                    int start = 0;
                    int end = line.Length;
                    while (start < end && IsCustomAssocTrimWhitespace(line[start])) ++start;
                    while (end > start && IsCustomAssocTrimWhitespace(line[end - 1])) --end;
                    if (start >= end)
                        continue;

                    string trimmed = line.Substring(start, end - start);
                    if (trimmed.StartsWith("#", StringComparison.Ordinal) ||
                        trimmed.StartsWith(";", StringComparison.Ordinal) ||
                        trimmed.StartsWith("//", StringComparison.Ordinal))
                    {
                        continue;
                    }

                    char firstCh = trimmed[0];
                    int headLen = 1;
                    if (char.IsControl(firstCh))
                    {
                        error = "Line " + lineNum + " contains an invalid control character.";
                        return false;
                    }
                    if (char.IsHighSurrogate(firstCh))
                    {
                        if (trimmed.Length < 2 || !char.IsLowSurrogate(trimmed[1]))
                        {
                            error = "Line " + lineNum + " contains an unpaired UTF-16 surrogate.";
                            return false;
                        }
                        headLen = 2;
                    }
                    else if (char.IsLowSurrogate(firstCh))
                    {
                        error = "Line " + lineNum + " contains an unpaired UTF-16 surrogate.";
                        return false;
                    }

                    if (trimmed.Length <= headLen)
                    {
                        error = "Line " + lineNum + " is incomplete (expected a 2+ character phrase or 'head<TAB>tail1,tail2').";
                        return false;
                    }

                    string head = trimmed.Substring(0, headLen);
                    string afterHead = trimmed.Substring(headLen);

                    List<string> tails;
                    HashSet<string> seen;
                    if (!headMap.TryGetValue(head, out tails))
                    {
                        tails = new List<string>();
                        seen = new HashSet<string>(StringComparer.Ordinal);
                        headOrder.Add(head);
                        headMap[head] = tails;
                        headSeen[head] = seen;
                    }
                    else
                    {
                        seen = headSeen[head];
                    }

                    if (IsCustomAssocHeadDelimiter(afterHead[0]))
                    {
                        int rPos = 0;
                        while (rPos < afterHead.Length && IsCustomAssocHeadDelimiter(afterHead[rPos])) ++rPos;
                        if (rPos >= afterHead.Length)
                        {
                            error = "Line " + lineNum + " has no continuation tails after the delimiter.";
                            return false;
                        }
                        string rest = afterHead.Substring(rPos);
                        string[] parts = rest.Split(CustomAssocTailSeparators, StringSplitOptions.RemoveEmptyEntries);
                        if (parts.Length == 0)
                        {
                            error = "Line " + lineNum + " has no valid continuation tails.";
                            return false;
                        }
                        for (int i = 0; i < parts.Length; ++i)
                        {
                            string tok = parts[i];
                            int tokScalars = CountUnicodeScalarsStrict(tok);
                            if (tokScalars <= 0 || tokScalars > 16)
                            {
                                error = "Line " + lineNum + " contains an invalid or overly long tail (>16 characters).";
                                return false;
                            }
                            if (tails.Count < AssociatedPhraseMaxTailsPerHead && seen.Add(tok))
                            {
                                tails.Add(tok);
                            }
                        }
                    }
                    else
                    {
                        for (int i = 0; i < afterHead.Length; ++i)
                        {
                            if (IsCustomAssocTrimWhitespace(afterHead[i]) ||
                                Array.IndexOf(CustomAssocTailSeparators, afterHead[i]) >= 0)
                            {
                                error = "Line " + lineNum + " contains unexpected whitespace or delimiter inside a phrase.";
                                return false;
                            }
                        }
                        int tailScalars = CountUnicodeScalarsStrict(afterHead);
                        if (tailScalars <= 0 || tailScalars > 16)
                        {
                            error = "Line " + lineNum + " contains an invalid or overly long phrase (>17 characters).";
                            return false;
                        }
                        if (tails.Count < AssociatedPhraseMaxTailsPerHead && seen.Add(afterHead))
                        {
                            tails.Add(afterHead);
                        }
                    }
                }
            }

            var sb = new StringBuilder();
            int totalHeads = 0;
            int totalTails = 0;
            for (int i = 0; i < headOrder.Count; ++i)
            {
                string h = headOrder[i];
                List<string> list = headMap[h];
                if (list.Count == 0) continue;
                ++totalHeads;
                totalTails += list.Count;
                sb.Append(h);
                sb.Append('\t');
                sb.Append(string.Join(",", list.ToArray()));
                sb.Append('\n');
            }

            if (totalHeads == 0 || totalTails == 0)
            {
                error = "No valid associated-phrase entries were found in the file.";
                return false;
            }

            string candidateUtf8 = sb.ToString();
            if (Encoding.UTF8.GetByteCount(candidateUtf8) > CustomAssociatedPhrasesMaxBytes)
            {
                error = "The custom associated-phrase file exceeds the 4 MiB normalized UTF-8 size limit.";
                return false;
            }

            normalizedUtf8 = candidateUtf8;
            headCount = totalHeads;
            tailCount = totalTails;
            return true;
        }

        public static void LoadCustomAssociatedPhrasesState(
            string userDir,
            out string normalizedUtf8,
            out int headCount,
            out int tailCount,
            out bool fileExistsOnDisk)
        {
            normalizedUtf8 = string.Empty;
            headCount = 0;
            tailCount = 0;
            string path = PathForCustomAssociatedPhrases(userDir);
            fileExistsOnDisk = File.Exists(path);
            if (!fileExistsOnDisk)
                return;
            try
            {
                byte[] raw = File.ReadAllBytes(path);
                string err;
                if (!TryParseCustomAssociatedPhrasesBytes(raw, out normalizedUtf8, out headCount, out tailCount, out err))
                {
                    normalizedUtf8 = string.Empty;
                    headCount = 0;
                    tailCount = 0;
                }
            }
            catch
            {
                normalizedUtf8 = string.Empty;
                headCount = 0;
                tailCount = 0;
            }
        }

        public static void SaveCustomAssociatedPhrasesAtomic(string userDir, string normalizedUtf8)
        {
            string path = PathForCustomAssociatedPhrases(userDir);
            if (string.IsNullOrWhiteSpace(normalizedUtf8))
            {
                for (int attempt = 0; attempt <= 10; ++attempt)
                {
                    try
                    {
                        if (!File.Exists(path))
                            return;
                        File.Delete(path);
                        return;
                    }
                    catch (FileNotFoundException)
                    {
                        return;
                    }
                    catch (DirectoryNotFoundException)
                    {
                        return;
                    }
                    catch (IOException)
                    {
                        if (!File.Exists(path))
                            return;
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                    catch (UnauthorizedAccessException)
                    {
                        if (!File.Exists(path))
                            return;
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                }
                return;
            }

            string dir = Path.GetDirectoryName(path);
            if (!string.IsNullOrEmpty(dir))
                Directory.CreateDirectory(dir);

            // Write sibling .tmp directly inside %APPDATA%\KeyKey so NTFS inherits S-1-15-2-1
            // AppContainer read DACLs (never staging via %TEMP%).
            string tmp = path + "." + Process.GetCurrentProcess().Id + "." + Environment.TickCount + ".tmp";
            try
            {
                File.WriteAllText(tmp, normalizedUtf8, new UTF8Encoding(false));
                for (int attempt = 0; attempt <= 10; ++attempt)
                {
                    try
                    {
                        ReplaceOrMoveFileAtomic(tmp, path);
                        break;
                    }
                    catch (IOException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                    catch (UnauthorizedAccessException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                }
            }
            catch
            {
                try { if (File.Exists(tmp)) File.Delete(tmp); } catch { }
                throw;
            }
        }

        public const string CustomEnglishTranslationFileName = "CustomEnglishTranslation.txt";
        public const int CustomEnglishTranslationMaxCandidatesPerWord = 24;
        public const int CustomEnglishTranslationMaxBytes = 4 * 1024 * 1024;

        public static string PathForCustomEnglishTranslation(string userDir)
        {
            return Path.Combine(userDir, CustomEnglishTranslationFileName);
        }

        private static bool IsCustomEnglishWordChar(char ch)
        {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        }

        private static bool IsCustomEnglishKeyDelimiter(char ch)
        {
            return ch == '\t' || ch == '=' || ch == ':' || ch == '\uFF1A' || ch == ' ' || ch == '\u3000';
        }

        private static readonly char[] CustomEnglishCandidateSeparators = new[] { ',', '\uFF0C', '\u3001', ';', '\uFF1B', '\t', '/', '|' };

        public static bool TryParseCustomEnglishTranslationBytes(
            byte[] bytes,
            out string normalizedUtf8,
            out int wordCount,
            out int candidateCount,
            out string error)
        {
            normalizedUtf8 = string.Empty;
            wordCount = 0;
            candidateCount = 0;
            error = null;

            if (bytes == null || bytes.Length == 0)
            {
                error = "The custom English translation file is empty.";
                return false;
            }
            if (bytes.Length > CustomEnglishTranslationMaxBytes)
            {
                error = "The custom English translation file exceeds the 4 MiB size limit.";
                return false;
            }

            string decoded;
            if (!CinHelper.TryDecodeTraditionalTextBytes(bytes, out decoded, out error))
            {
                return false;
            }

            var wordOrder = new List<string>();
            var wordMap = new Dictionary<string, List<string>>(StringComparer.Ordinal);
            var wordSeen = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);

            int lineNum = 0;
            using (var reader = new StringReader(decoded))
            {
                string rawLine;
                while ((rawLine = reader.ReadLine()) != null)
                {
                    ++lineNum;
                    string line = lineNum == 1 ? rawLine.TrimStart('\uFEFF') : rawLine;
                    string trimmed = line.Trim();
                    if (trimmed.Length == 0 ||
                        trimmed.StartsWith("#", StringComparison.Ordinal) ||
                        trimmed.StartsWith(";", StringComparison.Ordinal) ||
                        trimmed.StartsWith("//", StringComparison.Ordinal))
                    {
                        continue;
                    }

                    int delimPos = -1;
                    for (int i = 0; i < trimmed.Length; ++i)
                    {
                        if (IsCustomEnglishKeyDelimiter(trimmed[i]))
                        {
                            delimPos = i;
                            break;
                        }
                    }
                    if (delimPos <= 0 || delimPos > 24)
                    {
                        error = "Line " + lineNum + " must start with a 1-24 letter English word followed by TAB, '=', or space.";
                        return false;
                    }

                    string rawKey = trimmed.Substring(0, delimPos);
                    for (int i = 0; i < rawKey.Length; ++i)
                    {
                        if (!IsCustomEnglishWordChar(rawKey[i]))
                        {
                            error = "Line " + lineNum + " English key must contain only ASCII letters A-Z.";
                            return false;
                        }
                    }
                    string key = rawKey.ToLowerInvariant();

                    int valPos = delimPos;
                    while (valPos < trimmed.Length && IsCustomEnglishKeyDelimiter(trimmed[valPos])) ++valPos;
                    if (valPos >= trimmed.Length)
                    {
                        error = "Line " + lineNum + " has no translations after the English word.";
                        return false;
                    }
                    string rest = trimmed.Substring(valPos);
                    string[] parts = rest.Split(CustomEnglishCandidateSeparators, StringSplitOptions.RemoveEmptyEntries);
                    if (parts.Length == 0)
                    {
                        error = "Line " + lineNum + " has no valid translation candidates.";
                        return false;
                    }

                    List<string> cands;
                    HashSet<string> seen;
                    if (!wordMap.TryGetValue(key, out cands))
                    {
                        cands = new List<string>();
                        seen = new HashSet<string>(StringComparer.Ordinal);
                        wordOrder.Add(key);
                        wordMap[key] = cands;
                        wordSeen[key] = seen;
                    }
                    else
                    {
                        seen = wordSeen[key];
                    }

                    for (int i = 0; i < parts.Length; ++i)
                    {
                        string tok = parts[i].Trim();
                        int scalars = CountUnicodeScalarsStrict(tok);
                        if (scalars <= 0 || scalars > 24)
                        {
                            error = "Line " + lineNum + " contains an invalid or overly long translation (>24 characters).";
                            return false;
                        }
                        if (cands.Count < CustomEnglishTranslationMaxCandidatesPerWord && seen.Add(tok))
                        {
                            cands.Add(tok);
                        }
                    }
                }
            }

            var sb = new StringBuilder();
            int totalWords = 0;
            int totalCands = 0;
            for (int i = 0; i < wordOrder.Count; ++i)
            {
                string w = wordOrder[i];
                List<string> list = wordMap[w];
                if (list.Count == 0) continue;
                ++totalWords;
                totalCands += list.Count;
                sb.Append(w);
                sb.Append('\t');
                sb.Append(string.Join(",", list.ToArray()));
                sb.Append('\n');
            }

            if (totalWords == 0 || totalCands == 0)
            {
                error = "No valid English translation entries were found in the file.";
                return false;
            }

            string candidateUtf8 = sb.ToString();
            if (Encoding.UTF8.GetByteCount(candidateUtf8) > CustomEnglishTranslationMaxBytes)
            {
                error = "The custom English translation file exceeds the 4 MiB normalized UTF-8 size limit.";
                return false;
            }

            normalizedUtf8 = candidateUtf8;
            wordCount = totalWords;
            candidateCount = totalCands;
            return true;
        }

        public static void LoadCustomEnglishTranslationState(
            string userDir,
            out string normalizedUtf8,
            out int wordCount,
            out int candidateCount,
            out bool fileExistsOnDisk)
        {
            normalizedUtf8 = string.Empty;
            wordCount = 0;
            candidateCount = 0;
            string path = PathForCustomEnglishTranslation(userDir);
            fileExistsOnDisk = File.Exists(path);
            if (!fileExistsOnDisk)
                return;
            try
            {
                byte[] raw = File.ReadAllBytes(path);
                string err;
                if (!TryParseCustomEnglishTranslationBytes(raw, out normalizedUtf8, out wordCount, out candidateCount, out err))
                {
                    normalizedUtf8 = string.Empty;
                    wordCount = 0;
                    candidateCount = 0;
                }
            }
            catch
            {
                normalizedUtf8 = string.Empty;
                wordCount = 0;
                candidateCount = 0;
            }
        }

        public static void SaveCustomEnglishTranslationAtomic(string userDir, string normalizedUtf8)
        {
            string path = PathForCustomEnglishTranslation(userDir);
            if (string.IsNullOrWhiteSpace(normalizedUtf8))
            {
                for (int attempt = 0; attempt <= 10; ++attempt)
                {
                    try
                    {
                        if (!File.Exists(path))
                            return;
                        File.Delete(path);
                        return;
                    }
                    catch (FileNotFoundException)
                    {
                        return;
                    }
                    catch (DirectoryNotFoundException)
                    {
                        return;
                    }
                    catch (IOException)
                    {
                        if (!File.Exists(path))
                            return;
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                    catch (UnauthorizedAccessException)
                    {
                        if (!File.Exists(path))
                            return;
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                }
                return;
            }

            string dir = Path.GetDirectoryName(path);
            if (!string.IsNullOrEmpty(dir))
                Directory.CreateDirectory(dir);

            string tmp = path + "." + Process.GetCurrentProcess().Id + "." + Environment.TickCount + ".tmp";
            try
            {
                File.WriteAllText(tmp, normalizedUtf8, new UTF8Encoding(false));
                for (int attempt = 0; attempt <= 10; ++attempt)
                {
                    try
                    {
                        ReplaceOrMoveFileAtomic(tmp, path);
                        break;
                    }
                    catch (IOException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                    catch (UnauthorizedAccessException)
                    {
                        if (attempt == 10)
                            throw;
                        Thread.Sleep(10);
                    }
                }
            }
            catch
            {
                try { if (File.Exists(tmp)) File.Delete(tmp); } catch { }
                throw;
            }
        }

        public static void SignalConfigReload(string optionalUserDir = null)
        {
            try
            {
                var evSec = new EventWaitHandleSecurity();
                evSec.AddAccessRule(new EventWaitHandleAccessRule(
                    new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null),
                    EventWaitHandleRights.FullControl, AccessControlType.Allow));
                evSec.AddAccessRule(new EventWaitHandleAccessRule(
                    new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null),
                    EventWaitHandleRights.FullControl, AccessControlType.Allow));
                try
                {
                    var curUser = WindowsIdentity.GetCurrent().User;
                    if (curUser != null)
                    {
                        evSec.AddAccessRule(new EventWaitHandleAccessRule(
                            curUser, EventWaitHandleRights.FullControl, AccessControlType.Allow));
                    }
                }
                catch { }
                evSec.AddAccessRule(new EventWaitHandleAccessRule(
                    new SecurityIdentifier(WellKnownSidType.AuthenticatedUserSid, null),
                    EventWaitHandleRights.Synchronize | EventWaitHandleRights.Modify, AccessControlType.Allow));
                evSec.AddAccessRule(new EventWaitHandleAccessRule(
                    new SecurityIdentifier("S-1-15-2-1"),
                    EventWaitHandleRights.Synchronize, AccessControlType.Allow));

                bool createdNew;
                using (var ev = new EventWaitHandle(false, EventResetMode.ManualReset, ReloadEventName, out createdNew, evSec))
                {
                    ev.Set();
                }
            }
            catch
            {
                try
                {
                    using (var ev = EventWaitHandle.OpenExisting(ReloadEventName, EventWaitHandleRights.Modify | EventWaitHandleRights.Synchronize))
                    {
                        ev.Set();
                    }
                }
                catch
                {
                    try
                    {
                        using (var ev = new EventWaitHandle(false, EventResetMode.ManualReset, ReloadEventName))
                        {
                            ev.Set();
                        }
                    }
                    catch
                    {
                    }
                }
            }

            // AppContainer-visible reload generation stamp (written only when the KeyKey user directory already exists).
            try
            {
                string userDir = optionalUserDir;
                if (string.IsNullOrWhiteSpace(userDir))
                {
                    string envDir = Environment.GetEnvironmentVariable("KEYKEYWIN_USER_DIR");
                    if (!string.IsNullOrWhiteSpace(envDir))
                    {
                        userDir = envDir;
                    }
                    else
                    {
                        string appData = WinFormsDpiHelper.ResolveCanonicalRoamingAppData();
                        if (!string.IsNullOrWhiteSpace(appData))
                        {
                            userDir = Path.Combine(appData, "KeyKey");
                        }
                    }
                }
                if (!string.IsNullOrWhiteSpace(userDir) && Directory.Exists(userDir))
                {
                    string markerPath = Path.Combine(userDir, ReloadGenMarkerFileName);
                    int padLen = System.Threading.Interlocked.Increment(ref s_reloadGenPadSeq) & 7;
                    string token = DateTime.UtcNow.Ticks.ToString() + ":" + Guid.NewGuid().ToString("N") + new string(' ', padLen);
                    using (var fs = new FileStream(markerPath, FileMode.Create, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete))
                    using (var sw = new StreamWriter(fs, new UTF8Encoding(false)))
                    {
                        sw.Write(token);
                    }
                }
            }
            catch
            {
            }
        }
    }
}
