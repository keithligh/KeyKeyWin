using System;
using System.IO;
using System.Text;
using System.Windows.Forms;

namespace KeyKeyPreferences
{
    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            bool openPhrases = false;
            string installCinPath = null;
            string selfTestDir = null;

            for (int i = 0; i < args.Length; ++i)
            {
                if (string.Equals(args[i], "/phrases", StringComparison.OrdinalIgnoreCase))
                {
                    openPhrases = true;
                }
                else if (string.Equals(args[i], "/install-cin", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    installCinPath = args[++i];
                }
                else if (string.Equals(args[i], "--self-test", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    selfTestDir = args[++i];
                }
            }

            if (!string.IsNullOrEmpty(selfTestDir))
            {
                return RunSelfTest(selfTestDir);
            }

            string userDir = PlistStore.ResolveUserConfigDir();
            string systemDbPath = PlistStore.ResolveSystemDbPath();

            if (!string.IsNullOrEmpty(installCinPath))
            {
                bool ok = PreferencesForm.InstallCinFile(userDir, installCinPath);
                if (ok)
                {
                    PlistStore.SignalConfigReload();
                    return 0;
                }
                Console.Error.WriteLine("Failed to install .cin table: " + installCinPath);
                return 1;
            }

            using (var form = new PreferencesForm(userDir, systemDbPath, openPhrases))
            {
                Application.Run(form);
            }
            return 0;
        }

        private static int RunSelfTest(string isolatedDir)
        {
            try
            {
                if (Directory.Exists(isolatedDir))
                    Directory.Delete(isolatedDir, true);
                Directory.CreateDirectory(isolatedDir);

                string systemDb = PlistStore.ResolveSystemDbPath();
                string userDb = Path.Combine(isolatedDir, "OVIMMandarinPackage", "SmartMandarinUserData.db");

                // 1. Verify all three locales construct cleanly and round-trip save plist files.
                string[] locales = new[] { "zh-TW", "zh-CN", "en" };
                foreach (string loc in locales)
                {
                    using (var form = new PreferencesForm(isolatedDir, systemDb, false, loc))
                    {
                        form.SaveSettings();
                    }
                }

                string generalPlist = PlistStore.PathForModule(isolatedDir);
                if (!File.Exists(generalPlist))
                    throw new Exception("com.keykeywin.KeyKey.plist was not created.");
                if (!string.Equals(Path.GetFileName(generalPlist), "com.keykeywin.KeyKey.plist", StringComparison.Ordinal))
                    throw new Exception("Unexpected general plist filename: " + Path.GetFileName(generalPlist));

                var reloaded = PlistStore.Load(generalPlist);
                if (reloaded.GetString("PrimaryInputMethod") != "SmartMandarin")
                    throw new Exception("Unexpected PrimaryInputMethod after round-trip.");

                string cjPlist = PlistStore.PathForModule(isolatedDir, "Generic-cj-cin");
                var cjDoc = PlistStore.Load(cjPlist);
                if (!cjDoc.Strings.ContainsKey("ComposeWhileTyping") ||
                    !cjDoc.Strings.ContainsKey("MatchOneChar") ||
                    !cjDoc.Strings.ContainsKey("MatchZeroOrMoreChar") ||
                    cjDoc.Strings.ContainsKey("AutoCompose") ||
                    cjDoc.Strings.ContainsKey("MatchZeroOrMoreWildcardCharacter"))
                {
                    throw new Exception("Generic-cj-cin plist did not write canonical OVIMGeneric keys.");
                }

                string sampleCin = Path.Combine(isolatedDir, "sample_custom.cin");
                File.WriteAllText(sampleCin, "%gen_inp\n%ename Sample\n%cname Sample\n", new UTF8Encoding(false));
                if (!PreferencesForm.InstallCinFile(isolatedDir, sampleCin))
                    throw new Exception("InstallCinFile returned false.");
                string installedCin = Path.Combine(isolatedDir, "DataTables", "Generic", "sample_custom.cin");
                if (!File.Exists(installedCin))
                    throw new Exception("InstallCinFile did not install into DataTables\\Generic\\.");

                // Verify Preferences preserves active custom .cin PrimaryInputMethod on save
                reloaded.SetString("PrimaryInputMethod", "Generic-sample_custom-cin");
                PlistStore.SaveAtomic(generalPlist, reloaded);
                using (var customForm = new PreferencesForm(isolatedDir, systemDb, false, "en"))
                {
                    customForm.SaveSettings();
                }
                var afterCustomSave = PlistStore.Load(generalPlist);
                if (afterCustomSave.GetString("PrimaryInputMethod") != "Generic-sample_custom-cin")
                    throw new Exception("Preferences overwrote custom .cin PrimaryInputMethod: " + afterCustomSave.GetString("PrimaryInputMethod"));

                // 2. Verify native KeyKeyPhraseHelper.dll CRUD, syllable validation, key-based deletion & export/import.
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7") != 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate accepted mismatched syllable count.");

                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u6E2C\u8A66\u8A5E\u5F59", "\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA,\u310F\u3128\u311F\u02CB") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate failed.");
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate failed for second phrase.");

                int count = PhraseNative.KeyKeyPhrase_GetCount(userDb);
                if (count != 2)
                    throw new Exception("Expected 2 user phrases, got " + count);

                var pBuf = new StringBuilder(128);
                var rBuf = new StringBuilder(256);
                if (PhraseNative.KeyKeyPhrase_GetRow(userDb, 0, pBuf, pBuf.Capacity, rBuf, rBuf.Capacity) == 0)
                    throw new Exception("KeyKeyPhrase_GetRow failed.");
                if (pBuf.ToString() != "\u6E2C\u8A66\u8A5E\u5F59")
                    throw new Exception("Phrase mismatch: " + pBuf);

                // Delete first phrase by index, then delete second phrase by exact (phrase, reading) key after offset shifted.
                if (PhraseNative.KeyKeyPhrase_DeleteRow(userDb, 0) == 0)
                    throw new Exception("KeyKeyPhrase_DeleteRow failed.");
                if (PhraseNative.KeyKeyPhrase_DeletePhrase(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0)
                    throw new Exception("KeyKeyPhrase_DeletePhrase failed.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 0)
                    throw new Exception("Expected 0 user phrases after key-based delete.");

                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u6E2C\u8A66\u8A5E\u5F59", "\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA,\u310F\u3128\u311F\u02CB") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate re-insert failed.");

                string exportFile = Path.Combine(isolatedDir, "exported.txt");
                if (PhraseNative.KeyKeyPhrase_ExportFile(userDb, exportFile) == 0 || !File.Exists(exportFile))
                    throw new Exception("KeyKeyPhrase_ExportFile failed.");

                if (PhraseNative.KeyKeyPhrase_DeletePhrase(userDb, "\u6E2C\u8A66\u8A5E\u5F59", "\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA,\u310F\u3128\u311F\u02CB") == 0)
                    throw new Exception("KeyKeyPhrase_DeletePhrase failed on 4-char phrase.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 0)
                    throw new Exception("Expected 0 user phrases after delete.");

                if (PhraseNative.KeyKeyPhrase_ImportFile(userDb, exportFile) == 0)
                    throw new Exception("KeyKeyPhrase_ImportFile failed.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 1)
                    throw new Exception("Expected 1 user phrase after import.");

                if (File.Exists(systemDb))
                {
                    string[] readings = PhraseNative.LookupReadingsForChar(systemDb, "\u597D");
                    if (readings.Length == 0)
                        throw new Exception("LookupReadingsForChar returned 0 readings for 好.");
                }

                Console.WriteLine("KeyKeyPreferences self-test PASSED (3 locales, plist round-trip, PhraseBridge CRUD/import/export).");
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("KeyKeyPreferences self-test FAILED: " + ex);
                return 1;
            }
        }
    }
}
