//
// KeyKeyUninstall.cs
// Native Per-Monitor-DPI-V2 Windows 11 GUI Uninstaller for KeyKeyWin.
// Executes canonical COM/TSF/ACL unregistration directly in compiled C# via
// TsfHotSwapInterop.UninstallMachinePackage (zero scripting engines, zero console child processes),
// relocating via an Admin-ACL-restricted ProgramData staging directory so
// C:\Program Files\KeyKeyWin is never locked by the running uninstaller executable.
//

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using KeyKeyPreferences;
using KeyKeyWinNative;
using Microsoft.Win32;

[assembly: AssemblyTitle("KeyKey Uninstaller")]
[assembly: AssemblyDescription("KeyKey for Windows 11 Uninstaller")]
[assembly: AssemblyCompany("KeyKeyWin")]
[assembly: AssemblyProduct("KeyKey for Windows 11")]
[assembly: AssemblyCopyright("KeyKeyWin created by Keith Li. MIT License.")]

namespace KeyKeyInstaller
{
    internal static class KeyKeyUninstallProgram
    {
        private const string UninstallRegPath = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin";

        [STAThread]
        private static int Main(string[] args)
        {
            for (int i = 0; i < args.Length; ++i)
            {
                if (string.Equals(args[i], "--cleanup-worker", StringComparison.OrdinalIgnoreCase))
                {
                    return RunCleanupWorkerFromEnv();
                }
                if (string.Equals(args[i], "--stamp-pe-checksum", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    try
                    {
                        uint stamped = TsfHotSwapInterop.StampPeHeaderCheckSum(args[i + 1]);
                        Console.WriteLine("0x" + stamped.ToString("X8", CultureInfo.InvariantCulture));
                        return 0;
                    }
                    catch (Exception ex)
                    {
                        Console.Error.WriteLine("StampPeHeaderCheckSum failed: " + ex.Message);
                        return 1;
                    }
                }
                if (string.Equals(args[i], "--pack-payload-targz", StringComparison.OrdinalIgnoreCase) && i + 2 < args.Length)
                {
                    try
                    {
                        TsfHotSwapInterop.WriteDirectoryToTarGz(args[i + 1], args[i + 2]);
                        return 0;
                    }
                    catch (Exception ex)
                    {
                        Console.Error.WriteLine("WriteDirectoryToTarGz failed: " + ex.Message);
                        return 1;
                    }
                }
            }

            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            bool quiet = false;
            bool removeUserData = false;
            bool elevatedStage = false;
            bool elevatedRun = false;
            bool explicitInstallDir = false;
            string installDir = ResolveInstalledDir();
            string targetSid = "";
            string targetAppData = "";
            string stageDir = "";
            string selfTestDir = null;

            for (int i = 0; i < args.Length; ++i)
            {
                string a = args[i];
                if (string.Equals(a, "--quiet", StringComparison.OrdinalIgnoreCase) || string.Equals(a, "/S", StringComparison.OrdinalIgnoreCase))
                    quiet = true;
                else if (string.Equals(a, "--remove-user-data", StringComparison.OrdinalIgnoreCase))
                    removeUserData = true;
                else if (string.Equals(a, "--elevated-stage", StringComparison.OrdinalIgnoreCase))
                    elevatedStage = true;
                else if (string.Equals(a, "--elevated-run", StringComparison.OrdinalIgnoreCase))
                    elevatedRun = true;
                else if (string.Equals(a, "--install-dir", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    installDir = args[++i];
                    explicitInstallDir = true;
                }
                else if (string.Equals(a, "--target-sid", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    targetSid = args[++i];
                else if (string.Equals(a, "--target-appdata", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    targetAppData = args[++i];
                else if (string.Equals(a, "--stage-dir", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    stageDir = args[++i];
                else if (string.Equals(a, "--self-test", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    selfTestDir = args[++i];
            }

            if (!string.IsNullOrEmpty(selfTestDir))
            {
                return RunSelfTest(selfTestDir);
            }

            if (!elevatedStage && !elevatedRun)
            {
                if (string.IsNullOrEmpty(targetSid))
                {
                    try { targetSid = WindowsIdentity.GetCurrent().User.Value; } catch { }
                }
                if (string.IsNullOrEmpty(targetAppData))
                {
                    targetAppData = WinFormsDpiHelper.ResolveCanonicalRoamingAppData();
                }
            }

            string lang = DetectUiLanguage(targetAppData);

            if (elevatedStage)
            {
                return RunElevatedStageAndRelocate(installDir, explicitInstallDir, targetSid, targetAppData, removeUserData, quiet, lang);
            }
            if (elevatedRun)
            {
                return RunElevatedUninstallWorker(stageDir, installDir, explicitInstallDir, targetSid, targetAppData, removeUserData, quiet, lang);
            }

            if (!quiet)
            {
                using (var dlg = new UninstallDialog(lang, installDir, removeUserData))
                {
                    if (dlg.ShowDialog() != DialogResult.OK)
                    {
                        return 1602;
                    }
                    removeUserData = dlg.RemoveUserData;
                }
            }

            // Wave 2B C-M8: Pre-evict loaded DLLs in Process 1's interactive desktop user session before
            // UAC elevation (without ILOT_UNINSTALL) so mapped DLLs unlock cleanly and Over-the-Shoulder
            // UAC cancellation restores the active KeyKey session cleanly.
            string userKeyKeyDir = !string.IsNullOrWhiteSpace(targetAppData)
                ? Path.Combine(targetAppData, "KeyKey")
                : null;
            TipSessionSnapshot preSnap = null;
            if (!IsAdministrator())
            {
                try { preSnap = TsfHotSwapInterop.PreEvictLoadedKeyKeyRuntime(userKeyKeyDir); } catch { }
            }

            // Spawn elevated stage helper from current executable (trusted Program Files path) so
            // staging happens only after Administrator elevation into an Admin-only ProgramData folder.
            // Wait synchronously in BOTH interactive and --quiet modes so Revo Uninstaller, Windows 11
            // Settings ("Installed Apps"), and automation receive true completion and real exit codes.
            // TsfHotSwapInterop.UninstallMachinePackage quarantines our running KeyKeyUninstall.exe onto
            // the same NTFS volume so C:\Program Files\KeyKeyWin is deleted immediately before Process 1 exits.
            string selfExe = Assembly.GetExecutingAssembly().Location;
            string workerArgs = BuildWorkerArgs("--elevated-stage", "", explicitInstallDir ? installDir : "", targetSid, targetAppData, removeUserData, quiet);
            try
            {
                var psi = new ProcessStartInfo
                {
                    FileName = selfExe,
                    Arguments = workerArgs,
                    UseShellExecute = true,
                    Verb = "runas",
                    WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System)
                };
                using (Process proc = Process.Start(psi))
                {
                    if (proc == null)
                    {
                        try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                        return 1;
                    }
                    proc.WaitForExit();
                    if (proc.ExitCode == 0)
                    {
                        // Flush uninstalled TIP from interactive standard-user live Win+Space switcher (OTS UAC).
                        try
                        {
                            TsfHotSwapInterop.FlushUninstalledTipFromLiveSession(
                                TsfHotSwapInterop.TipIdHk,
                                TsfHotSwapInterop.TipIdTw,
                                userKeyKeyDir);
                            TsfHotSwapInterop.DismissAllKeyKeyPopupWindows(0);
                        }
                        catch { }
                    }
                    else
                    {
                        try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                    }
                    return proc.ExitCode;
                }
            }
            catch (System.ComponentModel.Win32Exception ex)
            {
                try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                if (ex.NativeErrorCode == 1223) // ERROR_CANCELLED (user clicked No on UAC)
                {
                    return 1602;
                }
                if (!quiet)
                {
                    MessageBox.Show(ex.Message, "KeyKey Uninstall", MessageBoxButtons.OK, MessageBoxIcon.Error);
                }
                return 1;
            }
        }

        private static bool IsAdministrator()
        {
            try
            {
                using (var id = WindowsIdentity.GetCurrent())
                {
                    return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
                }
            }
            catch
            {
                return false;
            }
        }

        private static int RunElevatedStageAndRelocate(
            string installDir, bool explicitInstallDir, string targetSid, string targetAppData, bool removeUserData, bool quiet, string lang)
        {
            if (!IsAdministrator())
            {
                return 5;
            }

            string srcExe = Assembly.GetExecutingAssembly().Location;
            // Create an Admin-only staging directory under ProgramData so non-admin processes cannot tamper.
            string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
            string stageDir = Path.Combine(progData, "KeyKeyWin-Uninst-" + Guid.NewGuid().ToString("N"));
            try
            {
                CreateAdminOnlyDirectory(stageDir);

                string stagedExe = Path.Combine(stageDir, "KeyKeyUninstall.exe");
                File.Copy(srcExe, stagedExe, true);

                string runArgs = BuildWorkerArgs("--elevated-run", stageDir, explicitInstallDir ? installDir : "", targetSid, targetAppData, removeUserData, quiet);
                var psi = new ProcessStartInfo
                {
                    FileName = stagedExe,
                    Arguments = runArgs,
                    UseShellExecute = false,
                    WorkingDirectory = progData
                };
                using (Process p = Process.Start(psi))
                {
                    if (p == null)
                    {
                        try { if (Directory.Exists(stageDir)) Directory.Delete(stageDir, true); } catch { }
                        return 1;
                    }
                    p.WaitForExit();
                    return p.ExitCode;
                }
            }
            catch (Exception ex)
            {
                try { if (Directory.Exists(stageDir)) Directory.Delete(stageDir, true); } catch { }
                if (!quiet)
                {
                    MessageBox.Show(ex.Message, "KeyKey Uninstall", MessageBoxButtons.OK, MessageBoxIcon.Error);
                }
                return 1;
            }
        }

        private static void CreateAdminOnlyDirectory(string dirPath)
        {
            TsfHotSwapInterop.CreateAdminOnlyDirectory(dirPath);
        }

        private static int RunElevatedUninstallWorker(
            string stageDir, string installDir, bool explicitInstallDir, string targetSid, string targetAppData, bool removeUserData, bool quiet, string lang)
        {
            if (!IsAdministrator()) return 5;

            int exitCode = 1;
            string callerSelfExePath = null;
            string callerInstallDirPath = null;
            string callerSelfExeSha256 = null;
            long callerSelfExeMtimeTicks = 0;
            string quarantineDirPath = null;
            try
            {
                string effectiveDir = explicitInstallDir ? installDir : ResolveInstalledDir();
                if (!string.IsNullOrWhiteSpace(effectiveDir))
                {
                    string candidateSelfExe = Path.Combine(effectiveDir, "KeyKeyUninstall.exe");
                    if (File.Exists(candidateSelfExe))
                    {
                        string hashHex = ComputeFileSha256Hex(candidateSelfExe);
                        if (!string.IsNullOrEmpty(hashHex))
                        {
                            callerSelfExePath = candidateSelfExe;
                            callerInstallDirPath = effectiveDir;
                            callerSelfExeSha256 = hashHex;
                            try { callerSelfExeMtimeTicks = File.GetLastWriteTimeUtc(candidateSelfExe).Ticks; } catch { callerSelfExeMtimeTicks = 0; }
                        }
                    }
                }

                string errorText = "";
                Func<int> runUninstall = () =>
                {
                    try
                    {
                        UninstallMachineResult res = TsfHotSwapInterop.UninstallMachinePackage(
                            effectiveDir,
                            explicitInstallDir,
                            targetSid,
                            targetAppData,
                            false,
                            removeUserData,
                            callerSelfExePath ?? "",
                            "",
                            stageDir ?? "",
                            null);
                        quarantineDirPath = (res != null && !string.IsNullOrWhiteSpace(res.QuarantineDir))
                            ? res.QuarantineDir
                            : null;
                        return 0;
                    }
                    catch (Exception ex)
                    {
                        errorText = ex.Message;
                        return 1;
                    }
                };

                if (quiet)
                {
                    exitCode = runUninstall();
                }
                else
                {
                    using (var prog = new ProgressDialog(lang))
                    {
                        prog.Shown += async (s, e) =>
                        {
                            exitCode = await Task.Run(runUninstall);
                            prog.Close();
                        };
                        Application.Run(prog);
                    }
                }

                if (!quiet)
                {
                    if (exitCode == 0)
                    {
                        string doneMsg = removeUserData
                            ? T(lang, "已完整移除 KeyKey for Windows 11 及個人設定資料。", "已完整移除 KeyKey for Windows 11 及个人设置数据。", "KeyKey for Windows 11 and your user data have been removed.")
                            : T(lang, "已成功解除安裝 KeyKey for Windows 11。\n您的個人詞庫與自訂 .cin 表格已保留於 %APPDATA%\\KeyKey。", "已成功卸载 KeyKey for Windows 11。\n您的个人词库与自定义 .cin 码表已保留于 %APPDATA%\\KeyKey。", "KeyKey for Windows 11 has been uninstalled.\nYour personal phrases and custom .cin tables were preserved in %APPDATA%\\KeyKey.");
                        MessageBox.Show(doneMsg, T(lang, "解除安裝完成", "卸载完成", "Uninstall Complete"), MessageBoxButtons.OK, MessageBoxIcon.Information);
                    }
                    else
                    {
                        string failMsg = T(lang, "解除安裝過程中發生錯誤：", "卸载过程中发生错误：", "An error occurred during uninstallation:") + "\n\n" + errorText;
                        MessageBox.Show(failMsg, T(lang, "解除安裝失敗", "卸载失败", "Uninstall Failed"), MessageBoxButtons.OK, MessageBoxIcon.Error);
                    }
                }

                return exitCode;
            }
            finally
            {
                string ignoredSweeperDir;
                string ignoredSweeperExe;
                using (Process sweepProc = ScheduleSelfCleanupCore(
                    stageDir,
                    (exitCode == 0) ? callerSelfExePath : null,
                    (exitCode == 0) ? callerInstallDirPath : null,
                    (exitCode == 0) ? callerSelfExeSha256 : null,
                    (exitCode == 0) ? quarantineDirPath : null,
                    true,
                    true,
                    out ignoredSweeperDir,
                    out ignoredSweeperExe,
                    (exitCode == 0) ? callerSelfExeMtimeTicks : 0L))
                {
                }
            }
        }

        internal static string ComputeFileSha256Hex(string filePath)
        {
            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return null;
            try
            {
                using (var sha = SHA256.Create())
                using (var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                {
                    byte[] hash = sha.ComputeHash(fs);
                    var sb = new StringBuilder(hash.Length * 2);
                    for (int i = 0; i < hash.Length; ++i)
                    {
                        sb.Append(hash[i].ToString("X2", CultureInfo.InvariantCulture));
                    }
                    return sb.ToString();
                }
            }
            catch
            {
                return null;
            }
        }

        internal static bool ValidateSelfCleanupPaths(
            string stageDir, string quietSelfExe, string quietInstallDir, string quietSelfSha256,
            out string fullStage, out string fullQuietExe, out string fullQuietDir, out string validSha256,
            string quarantineDir, out string fullQuarantineDir)
        {
            fullStage = null;
            fullQuietExe = null;
            fullQuietDir = null;
            validSha256 = null;
            fullQuarantineDir = null;
            if (string.IsNullOrWhiteSpace(stageDir)) return false;
            string s = Path.GetFullPath(stageDir).TrimEnd('\\', '/');
            string leaf = Path.GetFileName(s);
            if (string.IsNullOrEmpty(leaf) || !leaf.StartsWith("KeyKeyWin-Uninst-", StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }
            fullStage = s;

            if (!string.IsNullOrWhiteSpace(quietSelfExe) && !string.IsNullOrWhiteSpace(quietSelfSha256))
            {
                string fullExe = Path.GetFullPath(quietSelfExe);
                if (string.Equals(Path.GetFileName(fullExe), "KeyKeyUninstall.exe", StringComparison.OrdinalIgnoreCase))
                {
                    fullQuietExe = fullExe;
                    validSha256 = quietSelfSha256.Trim().ToUpperInvariant();
                    if (!string.IsNullOrWhiteSpace(quietInstallDir))
                    {
                        string fullDir = Path.GetFullPath(quietInstallDir).TrimEnd('\\', '/');
                        if (fullDir.Length > 3)
                        {
                            fullQuietDir = fullDir;
                        }
                    }
                }
            }

            if (!string.IsNullOrWhiteSpace(quarantineDir))
            {
                string q = Path.GetFullPath(quarantineDir).TrimEnd('\\', '/');
                string qLeaf = Path.GetFileName(q);
                if (!string.IsNullOrEmpty(qLeaf) && qLeaf.StartsWith("KeyKeyWin-PendingDelete-", StringComparison.OrdinalIgnoreCase))
                {
                    fullQuarantineDir = q;
                }
            }
            return true;
        }

        private static bool TestTrustedQuarantineDirForCleanup(string dirPath, long expectedTicks, bool requireAdmin)
        {
            try
            {
                if (string.IsNullOrWhiteSpace(dirPath) || !Directory.Exists(dirPath)) return false;
                const FileAttributes dirOrReparse = FileAttributes.Directory | FileAttributes.ReparsePoint;
                if ((File.GetAttributes(dirPath) & dirOrReparse) != FileAttributes.Directory) return false;
                if (expectedTicks <= 0 || Directory.GetCreationTimeUtc(dirPath).Ticks != expectedTicks) return false;
                if (requireAdmin)
                {
                    string reason;
                    if (!TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(dirPath, out reason)) return false;
                    if ((File.GetAttributes(dirPath) & FileAttributes.ReparsePoint) != 0) return false;
                }
                return true;
            }
            catch
            {
                return false;
            }
        }

        private static int RunCleanupWorkerFromEnv()
        {
            string s = Environment.GetEnvironmentVariable("KK_CLEANUP_STAGE") ?? "";
            string qe = Environment.GetEnvironmentVariable("KK_CLEANUP_QUIET_EXE") ?? "";
            string qd = Environment.GetEnvironmentVariable("KK_CLEANUP_QUIET_DIR") ?? "";
            string qh = Environment.GetEnvironmentVariable("KK_CLEANUP_QUIET_SHA256") ?? "";
            string qr = Environment.GetEnvironmentVariable("KK_CLEANUP_QUARANTINE_DIR") ?? "";
            string qp = Environment.GetEnvironmentVariable("KK_CLEANUP_QPARENT_DIR") ?? "";
            bool qAdm = string.Equals(Environment.GetEnvironmentVariable("KK_CLEANUP_REQUIRE_QADMIN"), "1", StringComparison.Ordinal);
            bool sAdm = string.Equals(Environment.GetEnvironmentVariable("KK_CLEANUP_REQUIRE_SADMIN"), "1", StringComparison.Ordinal);

            long qrTk = 0;
            string rawQrTk = Environment.GetEnvironmentVariable("KK_CLEANUP_QUARANTINE_TICKS");
            if (!string.IsNullOrWhiteSpace(rawQrTk)) long.TryParse(rawQrTk, NumberStyles.Integer, CultureInfo.InvariantCulture, out qrTk);

            long qpTk = 0;
            string rawQpTk = Environment.GetEnvironmentVariable("KK_CLEANUP_QPARENT_TICKS");
            if (!string.IsNullOrWhiteSpace(rawQpTk)) long.TryParse(rawQpTk, NumberStyles.Integer, CultureInfo.InvariantCulture, out qpTk);

            long qeMtimeTk = 0;
            string rawQeMtimeTk = Environment.GetEnvironmentVariable("KK_CLEANUP_QUIET_MTIME_TICKS");
            if (!string.IsNullOrWhiteSpace(rawQeMtimeTk)) long.TryParse(rawQeMtimeTk, NumberStyles.Integer, CultureInfo.InvariantCulture, out qeMtimeTk);

            bool qdAllowed = !string.IsNullOrWhiteSpace(qd) && !string.IsNullOrWhiteSpace(qe) && !string.IsNullOrWhiteSpace(qh);

            for (int i = 0; i < 40; ++i)
            {
                Thread.Sleep(250);
                bool needQuietCheck = (!string.IsNullOrWhiteSpace(qe) && !string.IsNullOrWhiteSpace(qh) && File.Exists(qe)) ||
                                      (qdAllowed && !string.IsNullOrWhiteSpace(qd) && Directory.Exists(qd));
                if (needQuietCheck)
                {
                    bool lifeHeld;
                    using (TsfHotSwapInterop.InstallLifecycleLock lifeLock = TsfHotSwapInterop.TryAcquireInstallLifecycleLock(0, out lifeHeld))
                    {
                        if (lifeHeld && lifeLock != null)
                        {
                            bool reinstalled = false;
                            if (!string.IsNullOrWhiteSpace(qd))
                            {
                                try
                                {
                                    using (RegistryKey rk = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                                    using (RegistryKey uk = rk.OpenSubKey(UninstallRegPath, false))
                                    {
                                        if (uk != null)
                                        {
                                            string loc = uk.GetValue("InstallLocation") as string;
                                            if (!string.IsNullOrWhiteSpace(loc) &&
                                                string.Equals(loc.TrimEnd('\\', '/'), qd.TrimEnd('\\', '/'), StringComparison.OrdinalIgnoreCase))
                                            {
                                                reinstalled = true;
                                            }
                                        }
                                    }
                                }
                                catch { }
                            }

                            if (!string.IsNullOrWhiteSpace(qe) && !string.IsNullOrWhiteSpace(qh) && File.Exists(qe))
                            {
                                if (reinstalled)
                                {
                                    qe = "";
                                    qdAllowed = false;
                                }
                                else
                                {
                                    try
                                    {
                                        bool mtimeOk = true;
                                        if (qeMtimeTk > 0)
                                        {
                                            mtimeOk = (File.GetLastWriteTimeUtc(qe).Ticks == qeMtimeTk);
                                        }
                                        string cur = mtimeOk ? ComputeFileSha256Hex(qe) : null;
                                        if (mtimeOk && string.Equals(cur, qh, StringComparison.OrdinalIgnoreCase))
                                        {
                                            try { File.SetAttributes(qe, FileAttributes.Normal); } catch { }
                                            File.Delete(qe);
                                        }
                                        else
                                        {
                                            qe = "";
                                            qdAllowed = false;
                                        }
                                    }
                                    catch { }
                                }
                            }

                            if (qdAllowed && !string.IsNullOrWhiteSpace(qd) &&
                                (string.IsNullOrWhiteSpace(qe) || !File.Exists(qe)) &&
                                Directory.Exists(qd))
                            {
                                if (reinstalled)
                                {
                                    qdAllowed = false;
                                }
                                else
                                {
                                    try { Directory.Delete(qd, false); } catch { }
                                }
                            }
                        }
                    }
                }

                if (!string.IsNullOrWhiteSpace(qr) && Directory.Exists(qr))
                {
                    try
                    {
                        if (!TestTrustedQuarantineDirForCleanup(qr, qrTk, qAdm))
                        {
                            qr = "";
                            qp = "";
                        }
                        else
                        {
                            string[] files = Directory.GetFiles(qr, "*", SearchOption.TopDirectoryOnly);
                            for (int fi = 0; fi < files.Length; ++fi)
                            {
                                try
                                {
                                    if ((File.GetAttributes(files[fi]) & FileAttributes.ReparsePoint) == 0)
                                    {
                                        try { File.SetAttributes(files[fi], FileAttributes.Normal); } catch { }
                                        File.Delete(files[fi]);
                                    }
                                }
                                catch { }
                            }
                            if ((File.GetAttributes(qr) & FileAttributes.ReparsePoint) == 0 &&
                                Directory.GetFileSystemEntries(qr).Length == 0)
                            {
                                Directory.Delete(qr, false);
                            }
                            if (!Directory.Exists(qr)) qr = "";
                        }
                    }
                    catch { }
                }

                bool qpDone = true;
                if (!string.IsNullOrWhiteSpace(qp))
                {
                    if (!string.IsNullOrWhiteSpace(qr) && Directory.Exists(qr))
                    {
                        qpDone = false;
                    }
                    else if (!Directory.Exists(qp))
                    {
                        qp = "";
                        qpDone = true;
                    }
                    else
                    {
                        try
                        {
                            if (!TestTrustedQuarantineDirForCleanup(qp, qpTk, qAdm))
                            {
                                qp = "";
                                qpDone = true;
                            }
                            else if (Directory.GetFileSystemEntries(qp).Length > 0)
                            {
                                qp = "";
                                qpDone = true;
                            }
                            else
                            {
                                try { Directory.Delete(qp, false); } catch { }
                                qpDone = !Directory.Exists(qp);
                                if (qpDone) qp = "";
                            }
                        }
                        catch
                        {
                            qpDone = !Directory.Exists(qp);
                        }
                    }
                }

                if (!string.IsNullOrWhiteSpace(s) && Directory.Exists(s))
                {
                    try
                    {
                        string sNorm = Path.GetFullPath(s).TrimEnd('\\', '/');
                        string sLeaf = Path.GetFileName(sNorm);
                        const FileAttributes dirOrReparse = FileAttributes.Directory | FileAttributes.ReparsePoint;
                        bool sTrusted = !string.IsNullOrEmpty(sLeaf) &&
                                        sLeaf.StartsWith("KeyKeyWin-Uninst-", StringComparison.OrdinalIgnoreCase) &&
                                        (File.GetAttributes(sNorm) & dirOrReparse) == FileAttributes.Directory;
                        if (sTrusted && sAdm)
                        {
                            string sReason;
                            sTrusted = TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(sNorm, out sReason) &&
                                       (File.GetAttributes(sNorm) & FileAttributes.ReparsePoint) == 0;
                        }
                        if (!sTrusted)
                        {
                            s = "";
                        }
                        else
                        {
                            string[] stageFiles = Directory.GetFiles(sNorm, "*", SearchOption.TopDirectoryOnly);
                            for (int sf = 0; sf < stageFiles.Length; ++sf)
                            {
                                try
                                {
                                    if ((File.GetAttributes(stageFiles[sf]) & FileAttributes.ReparsePoint) == 0)
                                    {
                                        try { File.SetAttributes(stageFiles[sf], FileAttributes.Normal); } catch { }
                                        File.Delete(stageFiles[sf]);
                                    }
                                }
                                catch { }
                            }
                            if ((File.GetAttributes(sNorm) & FileAttributes.ReparsePoint) == 0 &&
                                Directory.GetFileSystemEntries(sNorm).Length == 0)
                            {
                                Directory.Delete(sNorm, false);
                            }
                        }
                    }
                    catch { }
                }

                bool sDone = string.IsNullOrWhiteSpace(s) || !Directory.Exists(s);
                bool qDone = string.IsNullOrWhiteSpace(qe) || !File.Exists(qe);
                bool qdDone = !qdAllowed || string.IsNullOrWhiteSpace(qd) || !Directory.Exists(qd);
                bool qrDone = (string.IsNullOrWhiteSpace(qr) || !Directory.Exists(qr)) && qpDone;
                if (sDone && qDone && qdDone && qrDone)
                {
                    break;
                }
            }

            return 0;
        }

        private static Process ScheduleSelfCleanupCore(
            string stageDir,
            string quietSelfExe,
            string quietInstallDir,
            string quietSelfSha256,
            string quarantineDir,
            bool requireQuarantineAdminAcl,
            bool requireStageAdminAcl,
            out string sweeperDirPath,
            out string sweeperExePath,
            long quietSelfMtimeTicks = 0)
        {
            sweeperDirPath = null;
            sweeperExePath = null;
            try
            {
                string fullStage;
                string fullQuietExe;
                string fullQuietDir;
                string validSha256;
                string fullQuarantineDir;
                if (!ValidateSelfCleanupPaths(
                    stageDir, quietSelfExe, quietInstallDir, quietSelfSha256,
                    out fullStage, out fullQuietExe, out fullQuietDir, out validSha256,
                    quarantineDir, out fullQuarantineDir))
                {
                    return null;
                }

                string qrTicksStr = "";
                string qpDir = "";
                string qpTicksStr = "";
                if (!string.IsNullOrEmpty(fullQuarantineDir))
                {
                    try
                    {
                        bool qrValid = Directory.Exists(fullQuarantineDir) &&
                                       (File.GetAttributes(fullQuarantineDir) & (FileAttributes.Directory | FileAttributes.ReparsePoint)) == FileAttributes.Directory;
                        if (qrValid && requireQuarantineAdminAcl)
                        {
                            string qrPreReason;
                            qrValid = TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(fullQuarantineDir, out qrPreReason);
                        }
                        if (qrValid)
                        {
                            qrTicksStr = Directory.GetCreationTimeUtc(fullQuarantineDir).Ticks.ToString(CultureInfo.InvariantCulture);
                            string candParent = Path.GetDirectoryName(fullQuarantineDir.TrimEnd('\\', '/'));
                            if (!string.IsNullOrEmpty(candParent) &&
                                string.Equals(Path.GetFileName(candParent.TrimEnd('\\', '/')), "KeyKeyWin-PendingDelete", StringComparison.OrdinalIgnoreCase))
                            {
                                bool qpValid = Directory.Exists(candParent) &&
                                               (File.GetAttributes(candParent) & (FileAttributes.Directory | FileAttributes.ReparsePoint)) == FileAttributes.Directory;
                                if (qpValid && requireQuarantineAdminAcl)
                                {
                                    string qpPreReason;
                                    qpValid = TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(candParent, out qpPreReason);
                                }
                                if (qpValid)
                                {
                                    qpDir = candParent;
                                    qpTicksStr = Directory.GetCreationTimeUtc(candParent).Ticks.ToString(CultureInfo.InvariantCulture);
                                }
                            }
                        }
                        else
                        {
                            fullQuarantineDir = null;
                        }
                    }
                    catch
                    {
                        fullQuarantineDir = null;
                        qrTicksStr = "";
                        qpDir = "";
                        qpTicksStr = "";
                    }
                }

                // Launch a compiled C# --cleanup-worker copy from an ACL-isolated unique directory outside stageDir
                // (Admin+SYSTEM-only %ProgramData%\KeyKeyWin-Sweep-<guid> when elevated, preventing CWE-427 DLL
                // planting in world-writable C:\Windows\Temp; current-user-only protected directory in non-elevated
                // self-tests). Register MOVEFILE_DELAY_UNTIL_REBOOT child-first then dir when elevated.
                string selfExe = Assembly.GetExecutingAssembly().Location;
                bool elevated = IsAdministrator();
                if (elevated)
                {
                    string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
                    sweeperDirPath = Path.Combine(progData, "KeyKeyWin-Sweep-" + Guid.NewGuid().ToString("N"));
                    TsfHotSwapInterop.CreateAdminOnlyDirectory(sweeperDirPath);
                }
                else
                {
                    sweeperDirPath = Path.Combine(Path.GetTempPath(), "KeyKeyWin-Sweep-" + Guid.NewGuid().ToString("N"));
                    var curSid = WindowsIdentity.GetCurrent().User;
                    var userSec = new DirectorySecurity();
                    userSec.SetAccessRuleProtection(true, false);
                    userSec.AddAccessRule(new FileSystemAccessRule(
                        curSid,
                        FileSystemRights.FullControl,
                        InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                        PropagationFlags.None,
                        AccessControlType.Allow));
                    TsfHotSwapInterop.CreateNewDirectoryWithSecurity(sweeperDirPath, userSec);
                }

                sweeperExePath = Path.Combine(sweeperDirPath, "KeyKeyUninstSweep.exe");
                File.Copy(selfExe, sweeperExePath, true);

                var psi = new ProcessStartInfo
                {
                    FileName = sweeperExePath,
                    Arguments = "--cleanup-worker",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System)
                };
                long effectiveQeMtime = quietSelfMtimeTicks;
                if (effectiveQeMtime <= 0 && !string.IsNullOrWhiteSpace(fullQuietExe) && File.Exists(fullQuietExe))
                {
                    try { effectiveQeMtime = File.GetLastWriteTimeUtc(fullQuietExe).Ticks; } catch { effectiveQeMtime = 0; }
                }
                psi.EnvironmentVariables["KK_CLEANUP_STAGE"] = fullStage;
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_EXE"] = fullQuietExe ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_DIR"] = fullQuietDir ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_SHA256"] = validSha256 ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_MTIME_TICKS"] = (effectiveQeMtime > 0) ? effectiveQeMtime.ToString(CultureInfo.InvariantCulture) : "";
                psi.EnvironmentVariables["KK_CLEANUP_QUARANTINE_DIR"] = fullQuarantineDir ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUARANTINE_TICKS"] = qrTicksStr;
                psi.EnvironmentVariables["KK_CLEANUP_QPARENT_DIR"] = qpDir;
                psi.EnvironmentVariables["KK_CLEANUP_QPARENT_TICKS"] = qpTicksStr;
                psi.EnvironmentVariables["KK_CLEANUP_REQUIRE_QADMIN"] = requireQuarantineAdminAcl ? "1" : "0";
                psi.EnvironmentVariables["KK_CLEANUP_REQUIRE_SADMIN"] = requireStageAdminAcl ? "1" : "0";
                Process started = Process.Start(psi);
                if (started == null)
                {
                    try { if (!string.IsNullOrEmpty(sweeperExePath) && File.Exists(sweeperExePath)) File.Delete(sweeperExePath); } catch { }
                    try { if (!string.IsNullOrEmpty(sweeperDirPath)) TsfHotSwapInterop.TryDeleteEmptyNonReparseDirectory(sweeperDirPath); } catch { }
                    sweeperExePath = null;
                    sweeperDirPath = null;
                    return null;
                }
                if (elevated)
                {
                    try { PendingFileOps.MoveFileExDeleteOnReboot(sweeperExePath, IntPtr.Zero, 0x4); } catch { }
                    try { PendingFileOps.MoveFileExDeleteOnReboot(sweeperDirPath, IntPtr.Zero, 0x4); } catch { }
                }
                return started;
            }
            catch
            {
                try { if (!string.IsNullOrEmpty(sweeperExePath) && File.Exists(sweeperExePath)) File.Delete(sweeperExePath); } catch { }
                try { if (!string.IsNullOrEmpty(sweeperDirPath)) TsfHotSwapInterop.TryDeleteEmptyNonReparseDirectory(sweeperDirPath); } catch { }
                sweeperExePath = null;
                sweeperDirPath = null;
                return null;
            }
        }

        private static string BuildWorkerArgs(
            string modeFlag, string stageDir, string installDir, string targetSid, string targetAppData, bool removeUserData, bool quiet)
        {
            var sb = new StringBuilder();
            sb.Append(modeFlag);
            if (!string.IsNullOrEmpty(stageDir)) sb.Append(" --stage-dir ").Append(QuoteArg(stageDir));
            if (!string.IsNullOrEmpty(installDir)) sb.Append(" --install-dir ").Append(QuoteArg(installDir));
            if (!string.IsNullOrEmpty(targetSid)) sb.Append(" --target-sid ").Append(QuoteArg(targetSid));
            if (!string.IsNullOrEmpty(targetAppData)) sb.Append(" --target-appdata ").Append(QuoteArg(targetAppData));
            if (removeUserData) sb.Append(" --remove-user-data");
            if (quiet) sb.Append(" --quiet");
            return sb.ToString();
        }

        internal static string QuoteArg(string val)
        {
            return TsfHotSwapInterop.QuoteCommandLineArg(val);
        }

        private static string ResolveInstalledDir()
        {
            try
            {
                using (RegistryKey baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey k = baseKey.OpenSubKey(UninstallRegPath, false))
                {
                    if (k != null)
                    {
                        string loc = k.GetValue("InstallLocation") as string;
                        if (!string.IsNullOrWhiteSpace(loc)) return loc;
                    }
                }
            }
            catch
            {
            }
            return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "KeyKeyWin");
        }

        private static string DetectUiLanguage(string targetAppData = "")
        {
            string canonicalAppData = WinFormsDpiHelper.ResolveCanonicalRoamingAppData();
            string[] roots = !string.IsNullOrWhiteSpace(targetAppData)
                ? new[] { targetAppData, canonicalAppData }
                : new[] { canonicalAppData };

            foreach (string appDataRoot in roots)
            {
                if (string.IsNullOrWhiteSpace(appDataRoot)) continue;
                try
                {
                    string plist = Path.Combine(appDataRoot, "KeyKey", "com.keykeywin.KeyKey.plist");
                    if (File.Exists(plist))
                    {
                        string text = File.ReadAllText(plist, Encoding.UTF8);
                        int idx = text.IndexOf("<key>UiLanguage</key>", StringComparison.Ordinal);
                        if (idx >= 0)
                        {
                            int s1 = text.IndexOf("<string>", idx, StringComparison.Ordinal);
                            int s2 = s1 >= 0 ? text.IndexOf("</string>", s1, StringComparison.Ordinal) : -1;
                            if (s1 >= 0 && s2 > s1)
                            {
                                string v = text.Substring(s1 + 8, s2 - s1 - 8).Trim();
                                return WinFormsDpiHelper.NormalizeUiLanguage(v);
                            }
                        }
                    }
                }
                catch
                {
                }
            }

            string ui = CultureInfo.CurrentUICulture.Name;
            if (ui.StartsWith("zh-CN", StringComparison.OrdinalIgnoreCase) || ui.StartsWith("zh-SG", StringComparison.OrdinalIgnoreCase) || ui.StartsWith("zh-Hans", StringComparison.OrdinalIgnoreCase))
                return "zh-CN";
            if (ui.StartsWith("zh", StringComparison.OrdinalIgnoreCase))
                return "zh-HK";
            return "en";
        }

        internal static string T(string lang, string hk, string cn, string en)
        {
            if (lang == "en") return en;
            if (lang == "zh-CN") return cn;
            return hk;
        }

        private static long RetryUntilCleared(Action sweepAction, Func<bool> stillExists, int timeoutMs, int pollMs)
        {
            if (sweepAction == null) throw new ArgumentNullException("sweepAction");
            if (stillExists == null) throw new ArgumentNullException("stillExists");

            int effectiveTimeout = (timeoutMs < 0) ? 0 : timeoutMs;
            int effectivePoll = (pollMs < 1) ? 1 : pollMs;
            Stopwatch sw = Stopwatch.StartNew();

            sweepAction();
            if (!stillExists())
            {
                return sw.ElapsedMilliseconds;
            }

            while (sw.ElapsedMilliseconds < effectiveTimeout)
            {
                long remaining = effectiveTimeout - sw.ElapsedMilliseconds;
                int sleepMs = (remaining < effectivePoll) ? (int)remaining : effectivePoll;
                if (sleepMs > 0)
                {
                    Thread.Sleep(sleepMs);
                }
                sweepAction();
                if (!stillExists())
                {
                    return sw.ElapsedMilliseconds;
                }
            }

            return -1;
        }

        private static string FormatResidualDirectoryDiagnostics(string dirPath)
        {
            try
            {
                if (string.IsNullOrWhiteSpace(dirPath)) return "<empty-path>";
                string fullRoot = Path.GetFullPath(dirPath).TrimEnd('\\', '/');
                if (!Directory.Exists(fullRoot)) return "gone";

                try
                {
                    FileAttributes rootAttrs = File.GetAttributes(fullRoot);
                    if ((rootAttrs & FileAttributes.ReparsePoint) != 0)
                    {
                        return "root=" + fullRoot + " (reparse-point skipped)";
                    }
                }
                catch (Exception ex)
                {
                    return "root=" + fullRoot + " (rootAttrErr=" + ex.GetType().Name + ": " + ex.Message + ")";
                }

                const int maxEntries = 32;
                var queue = new Queue<string>();
                var files = new List<string>();
                var subDirs = new List<string>();
                var attrErrs = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                var reparseEntries = new List<string>();
                bool truncated = false;
                queue.Enqueue(fullRoot);

                while (queue.Count > 0 && (files.Count + subDirs.Count + reparseEntries.Count) < maxEntries)
                {
                    string cur = queue.Dequeue();
                    string[] children;
                    try
                    {
                        children = Directory.GetFileSystemEntries(cur);
                    }
                    catch (Exception ex)
                    {
                        attrErrs[cur] = "enumErr:" + ex.GetType().Name;
                        continue;
                    }
                    for (int i = 0; i < children.Length; ++i)
                    {
                        if ((files.Count + subDirs.Count + reparseEntries.Count) >= maxEntries)
                        {
                            truncated = true;
                            break;
                        }
                        string child = children[i];
                        try
                        {
                            FileAttributes attrs = File.GetAttributes(child);
                            if ((attrs & FileAttributes.ReparsePoint) != 0)
                            {
                                reparseEntries.Add(child);
                                continue;
                            }
                            if ((attrs & FileAttributes.Directory) != 0)
                            {
                                subDirs.Add(child);
                                queue.Enqueue(child);
                            }
                            else
                            {
                                files.Add(child);
                            }
                        }
                        catch (Exception ex)
                        {
                            // On NTFS, STATUS_DELETE_PENDING files still appear in GetFileSystemEntries while
                            // GetAttributes throws UnauthorizedAccessException (Win32 5); keep probing them.
                            attrErrs[child] = "attrErr:" + ex.GetType().Name;
                            files.Add(child);
                        }
                    }
                }

                var parts = new List<string>();
                for (int i = 0; i < files.Count; ++i)
                {
                    string f = files[i];
                    string rel = f.StartsWith(fullRoot + "\\", StringComparison.OrdinalIgnoreCase)
                        ? f.Substring(fullRoot.Length + 1)
                        : Path.GetFileName(f);
                    string attrDesc;
                    if (!attrErrs.TryGetValue(f, out attrDesc))
                    {
                        try { attrDesc = File.GetAttributes(f).ToString(); }
                        catch (Exception ex) { attrDesc = "attrErr:" + ex.GetType().Name; }
                    }
                    int openErr = 0;
                    IntPtr hProbe = SelfTestNative.CreateFileW(
                        f,
                        0x00010000u /* DELETE */,
                        0u,
                        IntPtr.Zero,
                        3u /* OPEN_EXISTING */,
                        0x00200000u /* FILE_FLAG_OPEN_REPARSE_POINT */,
                        IntPtr.Zero);
                    if (hProbe == IntPtr.Zero || hProbe == new IntPtr(-1))
                    {
                        openErr = Marshal.GetLastWin32Error();
                    }
                    else
                    {
                        SelfTestNative.CloseHandle(hProbe);
                    }
                    bool delOk = SelfTestNative.DeleteFileW(f);
                    int delErr = delOk ? 0 : Marshal.GetLastWin32Error();
                    parts.Add(rel + "(attrs=" + attrDesc + ",openErr=" + openErr + ",delOk=" + delOk + ",delErr=" + delErr + ")");
                }

                for (int i = subDirs.Count - 1; i >= 0; --i)
                {
                    string d = subDirs[i];
                    string rel = d.StartsWith(fullRoot + "\\", StringComparison.OrdinalIgnoreCase)
                        ? d.Substring(fullRoot.Length + 1)
                        : Path.GetFileName(d);
                    bool rmOk = SelfTestNative.RemoveDirectoryW(d);
                    int rmErr = rmOk ? 0 : Marshal.GetLastWin32Error();
                    parts.Add(rel + "/(rmOk=" + rmOk + ",rmErr=" + rmErr + ")");
                }

                for (int i = 0; i < reparseEntries.Count; ++i)
                {
                    string rp = reparseEntries[i];
                    string rel = rp.StartsWith(fullRoot + "\\", StringComparison.OrdinalIgnoreCase)
                        ? rp.Substring(fullRoot.Length + 1)
                        : Path.GetFileName(rp);
                    parts.Add(rel + "(reparse-skipped)");
                }

                bool rmDirOk = SelfTestNative.RemoveDirectoryW(fullRoot);
                int rmDirErr = rmDirOk ? 0 : Marshal.GetLastWin32Error();
                return "entries=[" + string.Join("; ", parts.ToArray()) + "],truncated=" + truncated +
                       ",rmDirOk=" + rmDirOk + ",rmDirErr=" + rmDirErr;
            }
            catch (Exception ex)
            {
                return "diagFailed=" + ex.GetType().Name + ":" + ex.Message;
            }
        }

        private static void DeleteDirectoryWithRetry(string dirPath, int timeoutMs = 10000, int pollMs = 100)
        {
            if (string.IsNullOrWhiteSpace(dirPath) || !Directory.Exists(dirPath))
            {
                return;
            }
            Exception lastEx = null;
            Stopwatch sw = Stopwatch.StartNew();
            long clearedMs = RetryUntilCleared(
                () =>
                {
                    if (!Directory.Exists(dirPath)) return;
                    try
                    {
                        Directory.Delete(dirPath, true);
                    }
                    catch (DirectoryNotFoundException)
                    {
                    }
                    catch (IOException ex)
                    {
                        lastEx = ex;
                    }
                    catch (UnauthorizedAccessException ex)
                    {
                        lastEx = ex;
                    }
                },
                () => Directory.Exists(dirPath),
                timeoutMs,
                pollMs);

            if (clearedMs < 0)
            {
                string lastDetail = (lastEx != null)
                    ? (lastEx.GetType().Name + ": " + lastEx.Message)
                    : "none";
                throw new IOException(
                    "Failed to delete directory '" + dirPath + "' within " + timeoutMs + "ms (elapsed=" +
                    sw.ElapsedMilliseconds + "ms, lastEx=" + lastDetail + ", diag=" +
                    FormatResidualDirectoryDiagnostics(dirPath) + ").",
                    lastEx);
            }
        }

        private static int RunSelfTest(string isolatedDir)
        {
            try
            {
                if (Directory.Exists(isolatedDir)) DeleteDirectoryWithRetry(isolatedDir, 10000, 100);
                Directory.CreateDirectory(isolatedDir);

                float?[] dpiScales = new float?[] { null, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
                string sampleInstallDir = Path.Combine(isolatedDir, @"Program Files\KeyKeyWin");
                foreach (string loc in new[] { "zh-HK", "zh-CN", "en" })
                {
                    for (int si = 0; si < dpiScales.Length; ++si)
                    {
                        using (var dlg = new UninstallDialog(loc, sampleInstallDir, false, dpiScales[si]))
                        {
                            if (dlg.RemoveUserData)
                                throw new Exception("Uninstaller must default to preserving user data (" + loc + ").");
                            if (dlg.AcceptButton != null)
                                throw new Exception("Uninstaller must not bind destructive Uninstall button to AcceptButton (" + loc + ").");
                            dlg.VerifyLayoutForTest(loc);
                        }
                        using (var prog = new ProgressDialog(loc, dpiScales[si]))
                        {
                            if (string.IsNullOrEmpty(prog.Text))
                                throw new Exception("ProgressDialog missing title (" + loc + ").");
                            prog.VerifyLayoutForTest(loc);
                        }
                    }
                }

                string sampleArgs = BuildWorkerArgs("--elevated-stage", "", @"C:\Program Files\KeyKeyWin", "S-1-5-21-123", @"C:\Users\Test\AppData\Roaming", false, true);
                if (!sampleArgs.Contains("--elevated-stage") || !sampleArgs.Contains("--quiet") || sampleArgs.Contains("--remove-user-data"))
                    throw new Exception("Unexpected worker args: " + sampleArgs);

                if (QuoteArg(@"C:\Program Files\KeyKeyWin\") != "\"C:\\Program Files\\KeyKeyWin\\\\\"")
                    throw new Exception("QuoteArg failed to escape trailing backslash: " + QuoteArg(@"C:\Program Files\KeyKeyWin\"));

                string fakeAppData = Path.Combine(isolatedDir, "roaming");
                Directory.CreateDirectory(Path.Combine(fakeAppData, "KeyKey"));
                File.WriteAllText(
                    Path.Combine(fakeAppData, "KeyKey", "com.keykeywin.KeyKey.plist"),
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict><key>UiLanguage</key><string>en</string></dict></plist>",
                    new UTF8Encoding(false));
                if (DetectUiLanguage(fakeAppData) != "en")
                    throw new Exception("DetectUiLanguage(targetAppData) did not honor target user UiLanguage.");

                // Verify ValidateSelfCleanupPaths safety guard, '&' install-dir handling, quarantine cleanup,
                // and SHA-256 identity binding using the compiled --cleanup-worker sweeper.
                string dummyS, dummyE, dummyD, dummyH, dummyQ;
                if (ValidateSelfCleanupPaths(Path.Combine(isolatedDir, "NotAStageDir"), null, null, null, out dummyS, out dummyE, out dummyD, out dummyH, null, out dummyQ))
                    throw new Exception("ValidateSelfCleanupPaths accepted non-KeyKeyWin-Uninst- stage directory.");
                if (!ValidateSelfCleanupPaths(
                        Path.Combine(isolatedDir, "KeyKeyWin-Uninst-valid"), null, null, null,
                        out dummyS, out dummyE, out dummyD, out dummyH,
                        Path.Combine(isolatedDir, "NotQuarantine"), out dummyQ) || dummyQ != null)
                    throw new Exception("ValidateSelfCleanupPaths accepted non-KeyKeyWin-PendingDelete- quarantine directory.");

                var tempSweeperDirsToClean = new List<string>();
                Action<Process, string, string> finishSweeper = (proc, sweeperDir, sweeperExe) =>
                {
                    if (proc != null)
                    {
                        try { proc.WaitForExit(15000); } catch { }
                        proc.Dispose();
                    }
                    if (!string.IsNullOrEmpty(sweeperExe))
                    {
                        try { if (File.Exists(sweeperExe)) File.Delete(sweeperExe); } catch { }
                    }
                    if (!string.IsNullOrEmpty(sweeperDir))
                    {
                        tempSweeperDirsToClean.Add(sweeperDir);
                    }
                };

                try
                {
                    bool isElevSelfTest = IsAdministrator();
                    string testStageDir = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-selftest");
                    string testQuietInstall = Path.Combine(isolatedDir, "Quiet & Install Sim");
                    string testQuietExe = Path.Combine(testQuietInstall, "KeyKeyUninstall.exe");
                    string testQuarantineOuter = Path.Combine(isolatedDir, "KeyKeyWin-PendingDelete");
                    string testQuarantineDir = Path.Combine(testQuarantineOuter, "KeyKeyWin-PendingDelete-selftest");
                    Directory.CreateDirectory(testQuietInstall);
                    if (isElevSelfTest)
                    {
                        TsfHotSwapInterop.CreateAdminOnlyDirectory(testStageDir);
                        TsfHotSwapInterop.EnsureTrustedDedicatedQuarantineContainer(testQuarantineOuter);
                        TsfHotSwapInterop.CreateAdminOnlyDirectory(testQuarantineDir);
                    }
                    else
                    {
                        Directory.CreateDirectory(testStageDir);
                        Directory.CreateDirectory(testQuarantineDir);
                    }
                    File.WriteAllText(Path.Combine(testStageDir, "dummy.txt"), "stage", new UTF8Encoding(false));
                    File.WriteAllText(testQuietExe, "exe-v1", new UTF8Encoding(false));
                    File.WriteAllText(Path.Combine(testQuarantineDir, "locked-0-KeyKeyUninstall.exe.pending"), "pending", new UTF8Encoding(false));
                    string exeHash = ComputeFileSha256Hex(testQuietExe);
                    if (string.IsNullOrEmpty(exeHash))
                        throw new Exception("ComputeFileSha256Hex returned empty for testQuietExe.");
                    // Hold a directory handle without FILE_SHARE_DELETE on testQuarantineOuter until testQuarantineDir
                    // is removed, deterministically proving the cleanup worker retries empty outer-container removal
                    // after a transient failure once the child directory is already gone.
                    IntPtr hOuterLock = SelfTestNative.CreateFileW(
                        testQuarantineOuter,
                        0x00100001u /*FILE_LIST_DIRECTORY | SYNCHRONIZE*/,
                        0x00000003u /*FILE_SHARE_READ | FILE_SHARE_WRITE (no FILE_SHARE_DELETE)*/,
                        IntPtr.Zero,
                        3u /*OPEN_EXISTING*/,
                        0x02000000u /*FILE_FLAG_BACKUP_SEMANTICS*/,
                        IntPtr.Zero);
                    if (hOuterLock == IntPtr.Zero || hOuterLock == new IntPtr(-1))
                        throw new Exception("Failed to open directory lock handle on testQuarantineOuter (Win32 " + Marshal.GetLastWin32Error() + ").");
                    Process sweeper1 = null;
                    string sweeper1Dir = null;
                    string sweeper1Path = null;
                    try
                    {
                        sweeper1 = ScheduleSelfCleanupCore(testStageDir, testQuietExe, testQuietInstall, exeHash, testQuarantineDir, isElevSelfTest, isElevSelfTest, out sweeper1Dir, out sweeper1Path);
                        if (sweeper1 == null)
                            throw new Exception("ScheduleSelfCleanupCore returned null for sweeper1.");
                        if (string.IsNullOrEmpty(sweeper1Dir) || !Path.GetFileName(sweeper1Dir).StartsWith("KeyKeyWin-Sweep-", StringComparison.OrdinalIgnoreCase))
                            throw new Exception("ScheduleSelfCleanupCore did not isolate sweeper EXE inside a KeyKeyWin-Sweep-<guid> directory.");
                        var childSw = Stopwatch.StartNew();
                        while (childSw.ElapsedMilliseconds < 60000 && Directory.Exists(testQuarantineDir))
                        {
                            Thread.Sleep(100);
                        }
                        if (Directory.Exists(testQuarantineDir))
                            throw new Exception("ScheduleSelfCleanupCore did not remove testQuarantineDir within 60s while outer parent handle was held.");
                        if (!Directory.Exists(testQuarantineOuter))
                            throw new Exception("Expected testQuarantineOuter to remain locked while held without FILE_SHARE_DELETE.");
                        Thread.Sleep(350);
                    }
                    finally
                    {
                        SelfTestNative.CloseHandle(hOuterLock);
                    }
                    var cleanupSw = Stopwatch.StartNew();
                    while (cleanupSw.ElapsedMilliseconds < 60000 && (Directory.Exists(testStageDir) || Directory.Exists(testQuietInstall) || Directory.Exists(testQuarantineDir) || Directory.Exists(testQuarantineOuter)))
                    {
                        Thread.Sleep(150);
                    }
                    finishSweeper(sweeper1, sweeper1Dir, sweeper1Path);
                    if (Directory.Exists(testStageDir) || Directory.Exists(testQuietInstall) || Directory.Exists(testQuarantineDir) || Directory.Exists(testQuarantineOuter))
                        throw new Exception("ScheduleSelfCleanupCore did not remove testStageDir, '&'-containing empty testQuietInstall, unlocked testQuarantineDir, and retried empty outer KeyKeyWin-PendingDelete within 60s (stageExists=" + Directory.Exists(testStageDir) + ", quietInstallExists=" + Directory.Exists(testQuietInstall) + ", quietExeExists=" + File.Exists(testQuietExe) + ", quarantineExists=" + Directory.Exists(testQuarantineDir) + ", quarantineOuterExists=" + Directory.Exists(testQuarantineOuter) + ").");

                    // Verify ScheduleSelfCleanupCore with requireQuarantineAdminAcl=true refuses to delete an untrusted inherited-ACL quarantine dir.
                    string testStageDir3 = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-untrustedq");
                    string untrustedQOuter = Path.Combine(isolatedDir, "UntrustedQParent", "KeyKeyWin-PendingDelete");
                    string untrustedQChild = Path.Combine(untrustedQOuter, "KeyKeyWin-PendingDelete-untrusted");
                    string untrustedQFile = Path.Combine(untrustedQChild, "keep.txt");
                    if (isElevSelfTest) TsfHotSwapInterop.CreateAdminOnlyDirectory(testStageDir3); else Directory.CreateDirectory(testStageDir3);
                    Directory.CreateDirectory(untrustedQChild);
                    File.WriteAllText(untrustedQFile, "keep", new UTF8Encoding(false));
                    string sweeper3Dir, sweeper3Path;
                    Process sweeper3 = ScheduleSelfCleanupCore(testStageDir3, null, null, null, untrustedQChild, true, isElevSelfTest, out sweeper3Dir, out sweeper3Path);
                    if (sweeper3 == null)
                        throw new Exception("ScheduleSelfCleanupCore returned null for sweeper3.");
                    var untrustedSw = Stopwatch.StartNew();
                    while (untrustedSw.ElapsedMilliseconds < 60000 && Directory.Exists(testStageDir3))
                    {
                        Thread.Sleep(150);
                    }
                    finishSweeper(sweeper3, sweeper3Dir, sweeper3Path);
                    if (Directory.Exists(testStageDir3))
                        throw new Exception("ScheduleSelfCleanupCore did not remove testStageDir3 within 60s.");
                    if (!File.Exists(untrustedQFile) || !Directory.Exists(untrustedQChild))
                        throw new Exception("ScheduleSelfCleanupCore erroneously deleted an untrusted inherited-ACL quarantine directory when requireQuarantineAdminAcl=true.");

                    // Verify RunCleanupWorkerFromEnv with requireStageAdminAcl=true refuses to delete an untrusted inherited-ACL stage dir.
                    string untrustedStageDir = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-untrustedstage");
                    string untrustedStageFile = Path.Combine(untrustedStageDir, "keep_stage.txt");
                    Directory.CreateDirectory(untrustedStageDir);
                    File.WriteAllText(untrustedStageFile, "keep-stage", new UTF8Encoding(false));
                    string sweeper4Dir, sweeper4Path;
                    Process sweeper4 = ScheduleSelfCleanupCore(untrustedStageDir, null, null, null, null, true, true, out sweeper4Dir, out sweeper4Path);
                    if (sweeper4 == null)
                        throw new Exception("ScheduleSelfCleanupCore returned null for untrusted-stage preservation test (sweeper4).");
                    bool sweeper4Exited = false;
                    int sweeper4ExitCode = -1;
                    try
                    {
                        sweeper4Exited = sweeper4.WaitForExit(60000);
                        if (sweeper4Exited) sweeper4ExitCode = sweeper4.ExitCode;
                    }
                    finally
                    {
                        finishSweeper(sweeper4, sweeper4Dir, sweeper4Path);
                    }
                    if (!sweeper4Exited)
                        throw new Exception("sweeper4 (--cleanup-worker) did not exit within 60s during untrusted-stage preservation test.");
                    if (sweeper4ExitCode != 0)
                        throw new Exception("sweeper4 (--cleanup-worker) exited with non-zero status " + sweeper4ExitCode + " during untrusted-stage preservation test.");
                    if (!File.Exists(untrustedStageFile) || !Directory.Exists(untrustedStageDir))
                        throw new Exception("RunCleanupWorkerFromEnv erroneously deleted an untrusted inherited-ACL stage directory when requireStageAdminAcl=true.");

                    // Verify SHA-256 identity guard refuses to delete a newly reinstalled replacement KeyKeyUninstall.exe.
                    string testStageDir2 = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-reinstallguard");
                    string testReinstallDir = Path.Combine(isolatedDir, "ReinstallGuardSim");
                    string testReinstallExe = Path.Combine(testReinstallDir, "KeyKeyUninstall.exe");
                    if (isElevSelfTest) TsfHotSwapInterop.CreateAdminOnlyDirectory(testStageDir2); else Directory.CreateDirectory(testStageDir2);
                    Directory.CreateDirectory(testReinstallDir);
                    File.WriteAllText(testReinstallExe, "exe-new-reinstall-v2", new UTF8Encoding(false));
                    string sweeper2Dir, sweeper2Path;
                    Process sweeper2 = ScheduleSelfCleanupCore(testStageDir2, testReinstallExe, testReinstallDir, exeHash, null, true, isElevSelfTest, out sweeper2Dir, out sweeper2Path);
                    if (sweeper2 == null)
                        throw new Exception("ScheduleSelfCleanupCore returned null for sweeper2.");
                    var guardSw = Stopwatch.StartNew();
                    while (guardSw.ElapsedMilliseconds < 60000 && Directory.Exists(testStageDir2))
                    {
                        Thread.Sleep(150);
                    }
                    finishSweeper(sweeper2, sweeper2Dir, sweeper2Path);
                    if (Directory.Exists(testStageDir2))
                        throw new Exception("ScheduleSelfCleanupCore did not remove testStageDir2 within 60s.");
                    if (!File.Exists(testReinstallExe))
                        throw new Exception("ScheduleSelfCleanupCore erroneously deleted a replacement KeyKeyUninstall.exe whose SHA-256 did not match!");

                    // Verify non-admin processes cannot pre-create/squat the elevated Admin-SID Private Namespace (ERROR_ACCESS_DENIED = 5).
                    if (!isElevSelfTest)
                    {
                        int nsProbeErr;
                        if (TsfHotSwapInterop.TryProbeAdminLifecycleNamespaceAccessForTest(out nsProbeErr) || nsProbeErr != 5)
                        {
                            throw new Exception("Expected non-elevated Admin private namespace creation to fail with ERROR_ACCESS_DENIED (5), got Win32 " + nsProbeErr + ".");
                        }
                    }

                    // Verify same-version reinstall serialization (Private Namespace lifecycle lock + mtime guard) preserves an
                    // identical-SHA-256 KeyKeyUninstall.exe staged before InstallLocation is written.
                    string testStageDir5 = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-sameverguard");
                    string sameVerDir = Path.Combine(isolatedDir, "SameVerReinstallSim");
                    string sameVerExe = Path.Combine(sameVerDir, "KeyKeyUninstall.exe");
                    if (isElevSelfTest) TsfHotSwapInterop.CreateAdminOnlyDirectory(testStageDir5); else Directory.CreateDirectory(testStageDir5);
                    Directory.CreateDirectory(sameVerDir);
                    File.WriteAllText(sameVerExe, "exe-v1", new UTF8Encoding(false));
                    long sameVerMtime0 = File.GetLastWriteTimeUtc(sameVerExe).Ticks;
                    string sweeper5Dir = null, sweeper5Path = null;
                    Process sweeper5 = null;
                    bool sweeper5Exited = false;
                    int sweeper5ExitCode = -1;
                    try
                    {
                        bool simInstallHeld;
                        using (TsfHotSwapInterop.InstallLifecycleLock simInstallLock = TsfHotSwapInterop.TryAcquireInstallLifecycleLock(5000, out simInstallHeld))
                        {
                            if (!simInstallHeld || simInstallLock == null)
                                throw new Exception("Failed to acquire install lifecycle lock for sweeper5 same-version reinstall test.");
                            sweeper5 = ScheduleSelfCleanupCore(
                                testStageDir5, sameVerExe, sameVerDir, exeHash, null, true, isElevSelfTest,
                                out sweeper5Dir, out sweeper5Path, sameVerMtime0);
                            if (sweeper5 == null)
                                throw new Exception("ScheduleSelfCleanupCore returned null for sweeper5.");
                            // Wait until sweeper5 finishes startup and completes stageDir5 deletion (proving the worker
                            // is actively polling!) while still holding simInstallLock, proving sameVerExe survives.
                            var s5StageSw = Stopwatch.StartNew();
                            while (s5StageSw.ElapsedMilliseconds < 10000 && Directory.Exists(testStageDir5))
                            {
                                Thread.Sleep(100);
                            }
                            if (Directory.Exists(testStageDir5))
                                throw new Exception("sweeper5 did not remove testStageDir5 while simInstallLock was held.");
                            Thread.Sleep(550);
                            if (!File.Exists(sameVerExe))
                                throw new Exception("sweeper5 deleted same-hash KeyKeyUninstall.exe while install lifecycle lock was held!");
                            File.SetLastWriteTimeUtc(sameVerExe, new DateTime(sameVerMtime0 + TimeSpan.FromSeconds(2).Ticks, DateTimeKind.Utc));
                        }
                        sweeper5Exited = sweeper5.WaitForExit(15000);
                        if (sweeper5Exited) sweeper5ExitCode = sweeper5.ExitCode;
                    }
                    finally
                    {
                        finishSweeper(sweeper5, sweeper5Dir, sweeper5Path);
                    }
                    if (!sweeper5Exited || sweeper5ExitCode != 0)
                        throw new Exception("sweeper5 did not exit cleanly after lock release (exited=" + sweeper5Exited + ", rc=" + sweeper5ExitCode + ").");
                    if (Directory.Exists(testStageDir5))
                        throw new Exception("sweeper5 did not remove testStageDir5 after lock release.");
                    if (!File.Exists(sameVerExe))
                        throw new Exception("sweeper5 erroneously deleted same-hash KeyKeyUninstall.exe after same-version reinstall timestamp advanced!");

                    // Verify unified TsfHotSwapInterop atomic CreateDirectoryW rejects pre-existing dirs (TOCTOU guard)
                    // and cross-session eviction event ACL includes Authenticated Users (OTS UAC) + S-1-15-2-1.
                    string atomicDir = Path.Combine(isolatedDir, "atomic_uninst_check");
                    var curUserSid = WindowsIdentity.GetCurrent().User;
                    var testDirSec = new DirectorySecurity();
                    testDirSec.SetAccessRuleProtection(true, false);
                    testDirSec.AddAccessRule(new FileSystemAccessRule(
                        curUserSid,
                        FileSystemRights.FullControl,
                        InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                        PropagationFlags.None,
                        AccessControlType.Allow));
                    TsfHotSwapInterop.CreateNewDirectoryWithSecurity(atomicDir, testDirSec);
                    bool rejectedDup = false;
                    try { TsfHotSwapInterop.CreateNewDirectoryWithSecurity(atomicDir, testDirSec); }
                    catch (IOException) { rejectedDup = true; }
                    if (!rejectedDup)
                        throw new Exception("TsfHotSwapInterop.CreateNewDirectoryWithSecurity accepted an already-existing directory.");

                    var adminsSidCheck = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                    var systemSidCheck = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
                    DirectorySecurity daclOnlySec = TsfHotSwapInterop.BuildAdminOnlyDirectorySecurity();
                    if (daclOnlySec.GetOwner(typeof(SecurityIdentifier)) != null)
                        throw new Exception("Parameterless BuildAdminOnlyDirectorySecurity() must remain DACL-only for KeyKeySetup compatibility.");
                    DirectorySecurity explicitOwnerSec = TsfHotSwapInterop.BuildAdminOnlyDirectorySecurity(true);
                    string explicitSddl = explicitOwnerSec.GetSecurityDescriptorSddlForm(AccessControlSections.Owner | AccessControlSections.Access);
                    if (!explicitSddl.StartsWith("O:BAD:P", StringComparison.Ordinal) && !explicitSddl.StartsWith("O:SYD:P", StringComparison.Ordinal))
                        throw new Exception("BuildAdminOnlyDirectorySecurity(true) missing explicit BA/SY owner or protected DACL: " + explicitSddl);
                    string secReason;
                    if (!TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtectedSecurity(explicitOwnerSec, out secReason))
                        throw new Exception("IsStrictlyAdminAndSystemOwnedAndProtectedSecurity rejected BuildAdminOnlyDirectorySecurity(true): " + secReason);

                    var inheritOnlySec = new DirectorySecurity();
                    inheritOnlySec.SetAccessRuleProtection(true, false);
                    inheritOnlySec.SetOwner(adminsSidCheck);
                    inheritOnlySec.AddAccessRule(new FileSystemAccessRule(
                        systemSidCheck, FileSystemRights.FullControl,
                        InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                        PropagationFlags.None, AccessControlType.Allow));
                    inheritOnlySec.AddAccessRule(new FileSystemAccessRule(
                        adminsSidCheck, FileSystemRights.FullControl,
                        InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                        PropagationFlags.InheritOnly, AccessControlType.Allow));
                    if (TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtectedSecurity(inheritOnlySec, out secReason))
                        throw new Exception("IsStrictlyAdminAndSystemOwnedAndProtectedSecurity accepted an InheritOnly Administrators FullControl rule.");

                    var badOwnerSec = TsfHotSwapInterop.BuildAdminOnlyDirectorySecurity(false);
                    badOwnerSec.SetOwner(new SecurityIdentifier("S-1-5-21-1-2-3-1001"));
                    if (TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtectedSecurity(badOwnerSec, out secReason))
                        throw new Exception("IsStrictlyAdminAndSystemOwnedAndProtectedSecurity accepted a non-admin owner SID.");

                    string missingDedBase = Path.Combine(isolatedDir, "MissingDedParent", "KeyKeyWin-PendingDelete");
                    string createdDedChild = TsfHotSwapInterop.CreateProtectedQuarantineChildDirectory(missingDedBase, false);
                    if (!Directory.Exists(createdDedChild) || !Path.GetFileName(createdDedChild).StartsWith("KeyKeyWin-PendingDelete-", StringComparison.OrdinalIgnoreCase))
                        throw new Exception("CreateProtectedQuarantineChildDirectory failed to create missing base and child directory.");

                    // Verify 3-arg pinned handle prevents concurrent SweepStaleQuarantineDirectories from deleting an empty quarantine dir before MoveFileExRename.
                    string pinBase = Path.Combine(isolatedDir, "PinnedQParent", "KeyKeyWin-PendingDelete");
                    IntPtr pinHandle = IntPtr.Zero;
                    string pinnedChild = TsfHotSwapInterop.CreateProtectedQuarantineChildDirectory(pinBase, false, out pinHandle);
                    try
                    {
                        if (pinHandle == IntPtr.Zero || pinHandle == new IntPtr(-1))
                            throw new Exception("CreateProtectedQuarantineChildDirectory(out pinHandle) returned invalid handle.");
                        TsfHotSwapInterop.SweepStaleQuarantineDirectories(pinBase, null, false);
                        if (!Directory.Exists(pinnedChild))
                            throw new Exception("SweepStaleQuarantineDirectories deleted a pinned empty quarantine directory while pin handle was held!");
                    }
                    finally
                    {
                        TsfHotSwapInterop.CloseNativeHandle(pinHandle);
                    }
                    long pinSweepMs = RetryUntilCleared(
                        () => TsfHotSwapInterop.SweepStaleQuarantineDirectories(pinBase, null, false),
                        () => Directory.Exists(pinnedChild) || Directory.Exists(pinBase),
                        10000,
                        100);
                    if (pinSweepMs < 0)
                    {
                        string diagTarget = Directory.Exists(pinBase) ? pinBase : pinnedChild;
                        throw new Exception(
                            "SweepStaleQuarantineDirectories did not remove empty quarantine directory and outer container after pin handle release (" +
                            "pinnedChildExists=" + Directory.Exists(pinnedChild) +
                            ", pinBaseExists=" + Directory.Exists(pinBase) +
                            ", diag=" + FormatResidualDirectoryDiagnostics(diagTarget) + ").");
                    }

                    string retireSimDir = Path.Combine(isolatedDir, "RetireFallbackSim", "Databases");
                    Directory.CreateDirectory(retireSimDir);
                    string retireTarget = Path.Combine(retireSimDir, "KeyKeyLexicon.klm");
                    File.WriteAllText(retireTarget, "klm-data", new UTF8Encoding(false));
                    string blockedBaseFile = Path.Combine(isolatedDir, "RetireFallbackSim", "KeyKeyWin-PendingDelete");
                    File.WriteAllText(blockedBaseFile, "blocker", new UTF8Encoding(false));
                    if (!TsfHotSwapInterop.TryRetireLockedFileOnVolume(retireTarget, blockedBaseFile, false, true) || File.Exists(retireTarget))
                        throw new Exception("TryRetireLockedFileOnVolume failed to fall back to same-volume parent directory when dedicated container was blocked.");
                    if (!File.Exists(blockedBaseFile) || Directory.GetDirectories(retireSimDir, "KeyKeyWin-PendingDelete-*").Length != 1)
                        throw new Exception("TryRetireLockedFileOnVolume fallback did not preserve blocked base or create a single sibling quarantine dir.");

                    string inhDir = Path.Combine(isolatedDir, "InheritedAclDir");
                    Directory.CreateDirectory(inhDir);
                    string inhReason;
                    if (TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(inhDir, out inhReason))
                        throw new Exception("TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected accepted a directory with inherited ACL.");
                    if (isElevSelfTest)
                    {
                        string strictDir = Path.Combine(isolatedDir, "StrictAdminDir");
                        TsfHotSwapInterop.CreateAdminOnlyDirectory(strictDir);
                        IdentityReference strictOwner = Directory.GetAccessControl(strictDir, AccessControlSections.Owner).GetOwner(typeof(SecurityIdentifier));
                        if (strictOwner == null || (!strictOwner.Equals(adminsSidCheck) && !strictOwner.Equals(systemSidCheck)))
                            throw new Exception("CreateAdminOnlyDirectory did not assign Administrators/SYSTEM owner on disk: " + (strictOwner != null ? strictOwner.Value : "null"));
                        string strictReason;
                        if (!TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(strictDir, out strictReason))
                            throw new Exception("TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected rejected CreateAdminOnlyDirectory: " + strictReason);

                        string legacyOuter = Path.Combine(isolatedDir, "LegacyUpgrade", "KeyKeyWin-PendingDelete");
                        Directory.CreateDirectory(legacyOuter);
                        string legacyReason;
                        if (TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(legacyOuter, out legacyReason))
                            throw new Exception("Expected newly created inherited-ACL legacyOuter to fail strict check before upgrade.");
                        TsfHotSwapInterop.EnsureTrustedDedicatedQuarantineContainer(legacyOuter);
                        if (!TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(legacyOuter, out legacyReason))
                            throw new Exception("EnsureTrustedDedicatedQuarantineContainer did not atomically upgrade empty inherited-ACL legacyOuter: " + legacyReason);

                        string legacyBusyOuter = Path.Combine(isolatedDir, "LegacyBusy", "KeyKeyWin-PendingDelete");
                        Directory.CreateDirectory(legacyBusyOuter);
                        string legacyStray = Path.Combine(legacyBusyOuter, "stray.txt");
                        File.WriteAllText(legacyStray, "keep", new UTF8Encoding(false));
                        string legacyBusyDb = Path.Combine(isolatedDir, "LegacyBusy", "Databases");
                        Directory.CreateDirectory(legacyBusyDb);
                        string legacyBusyKlm = Path.Combine(legacyBusyDb, "KeyKeyLexicon.klm");
                        File.WriteAllText(legacyBusyKlm, "klm", new UTF8Encoding(false));
                        if (!TsfHotSwapInterop.TryRetireLockedFileOnVolume(legacyBusyKlm, legacyBusyOuter, true, true) || File.Exists(legacyBusyKlm))
                            throw new Exception("TryRetireLockedFileOnVolume failed elevated fallback when legacy dedicated container was non-empty.");
                        if (!File.Exists(legacyStray))
                            throw new Exception("TryRetireLockedFileOnVolume disturbed non-empty legacy dedicated container during fallback.");
                        string[] fallbackDirs = Directory.GetDirectories(legacyBusyDb, "KeyKeyWin-PendingDelete-*");
                        if (fallbackDirs.Length != 1 || !TsfHotSwapInterop.IsStrictlyAdminAndSystemOwnedAndProtected(fallbackDirs[0], out legacyReason) ||
                            !File.Exists(Path.Combine(fallbackDirs[0], "locked-KeyKeyLexicon.klm.pending")))
                            throw new Exception("TryRetireLockedFileOnVolume elevated fallback did not create strict admin-only sibling quarantine directory.");
                    }

                    EventWaitHandleSecurity evSec = TsfHotSwapInterop.BuildCrossSessionEvictEventSecurity();
                    var authUsersSid = new SecurityIdentifier(WellKnownSidType.AuthenticatedUserSid, null);
                    var appPkgSid = new SecurityIdentifier("S-1-15-2-1");
                    bool sawAuthUsers = false;
                    bool sawAppPkg = false;
                    foreach (EventWaitHandleAccessRule r in evSec.GetAccessRules(true, false, typeof(SecurityIdentifier)))
                    {
                        if (r.IdentityReference.Equals(authUsersSid) &&
                            (r.EventWaitHandleRights & (EventWaitHandleRights.Synchronize | EventWaitHandleRights.Modify)) == (EventWaitHandleRights.Synchronize | EventWaitHandleRights.Modify))
                        {
                            sawAuthUsers = true;
                        }
                        if (r.IdentityReference.Equals(appPkgSid) &&
                            (r.EventWaitHandleRights & EventWaitHandleRights.Synchronize) != 0)
                        {
                            sawAppPkg = true;
                        }
                    }
                    if (!sawAuthUsers || !sawAppPkg)
                        throw new Exception("TsfHotSwapInterop.BuildCrossSessionEvictEventSecurity missing Authenticated Users or S-1-15-2-1 ACE.");

                    // 1. Compiled C# locale-independent SDDL Install -> Uninstall (Preserve) -> Reinstall round-trip.
                    // Use %TEMP% (where the user holds Full Control / WRITE_OWNER, matching %APPDATA%\KeyKey) so non-elevated CTest on D:\ can set Low-IL.
                    string ilBase = Path.Combine(Path.GetTempPath(), "kk_uninst_il_" + Guid.NewGuid().ToString("N"));
                    string ilUser = Path.Combine(ilBase, "KeyKey");
                    string ilMand = Path.Combine(ilUser, "OVIMMandarinPackage");
                    string ilDtGen = Path.Combine(ilUser, @"DataTables\Generic");
                    try
                    {
                        Directory.CreateDirectory(ilMand);
                        Directory.CreateDirectory(ilDtGen);
                        string plistF = Path.Combine(ilUser, "com.keykeywin.KeyKey.plist");
                        string dbF = Path.Combine(ilMand, "SmartMandarinUserData.db");
                        string cinF = Path.Combine(ilDtGen, "custom.cin");
                        File.WriteAllText(plistF, "<plist/>", new UTF8Encoding(false));
                        File.WriteAllText(dbF, "db", new UTF8Encoding(false));
                        File.WriteAllText(cinF, "%gen_inp", new UTF8Encoding(false));

                        // Phase A: Install sets Low-IL + S-1-15-2-1 on plist & SmartMandarinUserData.db, Medium-IL on DataTables\Generic\custom.cin
                        TsfHotSwapInterop.InitializeUserDataPermissions(ilUser, "", "");
                        foreach (string f in new[] { plistF, dbF })
                        {
                            string daclBefore = TsfHotSwapInterop.ReadSddl(f, 4u);
                            string lblBefore = TsfHotSwapInterop.ReadSddl(f, 16u);
                            if (!Regex.IsMatch(daclBefore, @"(;AC\)|S-1-15-2-1)") || !Regex.IsMatch(lblBefore, @"LW|S-1-16-4096"))
                            {
                                throw new Exception("Install missing expected S-1-15-2-1/Low-IL on " + f + ": dacl=" + daclBefore + " lbl=" + lblBefore);
                            }
                        }
                        string cinLblInst = TsfHotSwapInterop.ReadSddl(cinF, 16u);
                        if (Regex.IsMatch(cinLblInst, @"LW|S-1-16-4096") || !Regex.IsMatch(cinLblInst, @"ME|S-1-16-8192"))
                        {
                            throw new Exception("Install did not enforce Medium-IL on DataTables file " + cinF + ": lbl=" + cinLblInst);
                        }

                        // Phase B: Uninstall (Preserve) removes S-1-15-2-1 and raises all preserved files explicitly to Medium-IL
                        TsfHotSwapInterop.ResetUserDataPermissions(ilUser);
                        foreach (string f in new[] { plistF, dbF, cinF })
                        {
                            string daclAfter = TsfHotSwapInterop.ReadSddl(f, 4u);
                            string lblAfter = TsfHotSwapInterop.ReadSddl(f, 16u);
                            if (Regex.IsMatch(daclAfter, @"(;AC\)|S-1-15-2-1)") || Regex.IsMatch(lblAfter, @"LW|S-1-16-4096") || !Regex.IsMatch(lblAfter, @"ME|S-1-16-8192"))
                            {
                                throw new Exception("Post-uninstall SDDL mismatch on " + f + ": dacl=" + daclAfter + " lbl=" + lblAfter);
                            }
                        }

                        // Phase C: Reinstall over preserved Medium-IL files must lower plist AND SmartMandarinUserData.db back to Low-IL while keeping custom.cin Medium-IL
                        TsfHotSwapInterop.InitializeUserDataPermissions(ilUser, "", "");
                        foreach (string f in new[] { plistF, dbF })
                        {
                            string daclRe = TsfHotSwapInterop.ReadSddl(f, 4u);
                            string lblRe = TsfHotSwapInterop.ReadSddl(f, 16u);
                            if (!Regex.IsMatch(daclRe, @"(;AC\)|S-1-15-2-1)") || !Regex.IsMatch(lblRe, @"LW|S-1-16-4096"))
                            {
                                throw new Exception("Reinstall failed to restore S-1-15-2-1/Low-IL on preserved file " + f + ": dacl=" + daclRe + " lbl=" + lblRe);
                            }
                        }
                        string cinLblRe = TsfHotSwapInterop.ReadSddl(cinF, 16u);
                        if (Regex.IsMatch(cinLblRe, @"LW|S-1-16-4096") || !Regex.IsMatch(cinLblRe, @"ME|S-1-16-8192"))
                        {
                            throw new Exception("Reinstall failed to keep Medium-IL on DataTables file " + cinF + ": lbl=" + cinLblRe);
                        }
                    }
                    finally
                    {
                        try { if (Directory.Exists(ilBase)) Directory.Delete(ilBase, true); } catch { }
                    }

                    // 2, 3, 4. Hermetic compiled C# registry symmetry tests under isolated HKCU key
                    string regTestKeyName = @"Software\KeyKeyWin_UninstSelfTest_" + Process.GetCurrentProcess().Id.ToString(CultureInfo.InvariantCulture);
                    RegistryKey hkcu = Registry.CurrentUser;
                    try { hkcu.DeleteSubKeyTree(regTestKeyName, false); } catch { }
                    try
                    {
                        const RegistryValueOptions noExp = RegistryValueOptions.DoNotExpandEnvironmentNames;

                        // 2a. Pre-existing LegacyCustomCinProgId with NO Content Type + REG_EXPAND_SZ PerceivedType -> exact restore
                        using (RegistryKey clsExisting = hkcu.CreateSubKey(regTestKeyName + @"\ClassesExisting"))
                        {
                            using (RegistryKey seed = clsExisting.CreateSubKey(".cin"))
                            {
                                seed.SetValue("", "LegacyCustomCinProgId");
                                seed.SetValue("PerceivedType", @"%SystemRoot%\custom", RegistryValueKind.ExpandString);
                            }
                            CinAssociationSnapshot snapA = TsfHotSwapInterop.RegisterCinAssociation(clsExisting, @"C:\Program Files\KeyKeyWin\runtime-1\KeyKeyPreferences.exe", null, null);
                            CinAssociationSnapshot snapA2 = TsfHotSwapInterop.RegisterCinAssociation(clsExisting, @"C:\Program Files\KeyKeyWin\runtime-2\KeyKeyPreferences.exe", snapA, null);
                            TsfHotSwapInterop.RestoreCinAssociation(clsExisting, snapA2);
                            if (clsExisting.OpenSubKey("KeyKeyWin.CinFile", false) != null)
                                throw new Exception("KeyKeyWin.CinFile survived restore (case A).");
                            using (RegistryKey afterA = clsExisting.OpenSubKey(".cin", false))
                            {
                                if (afterA == null) throw new Exception("Pre-existing .cin key was erroneously deleted (case A).");
                                if (Convert.ToString(afterA.GetValue("", ""), CultureInfo.InvariantCulture) != "LegacyCustomCinProgId")
                                    throw new Exception("Default ProgId not restored to LegacyCustomCinProgId.");
                                if (afterA.GetValue("Content Type", null) != null)
                                    throw new Exception("Captured-absent Content Type was not removed (case A).");
                                if (Convert.ToString(afterA.GetValue("PerceivedType", "", noExp), CultureInfo.InvariantCulture) != @"%SystemRoot%\custom")
                                    throw new Exception("REG_EXPAND_SZ PerceivedType data not preserved verbatim.");
                                if (afterA.GetValueKind("PerceivedType") != RegistryValueKind.ExpandString)
                                    throw new Exception("REG_EXPAND_SZ kind not preserved.");
                                if (afterA.OpenSubKey("OpenWithProgids", false) != null)
                                    throw new Exception("Residual empty OpenWithProgids left on pre-existing .cin.");
                            }
                        }

                        // 2b. Newer third-party edit to PerceivedType after install is preserved on uninstall
                        using (RegistryKey clsEdited = hkcu.CreateSubKey(regTestKeyName + @"\ClassesEdited"))
                        {
                            CinAssociationSnapshot snapE = TsfHotSwapInterop.RegisterCinAssociation(clsEdited, @"C:\Program Files\KeyKeyWin\runtime-1\KeyKeyPreferences.exe", null, null);
                            using (RegistryKey editK = clsEdited.OpenSubKey(".cin", true))
                            {
                                editK.SetValue("PerceivedType", "document");
                            }
                            TsfHotSwapInterop.RestoreCinAssociation(clsEdited, snapE);
                            using (RegistryKey afterE = clsEdited.OpenSubKey(".cin", false))
                            {
                                if (afterE == null || Convert.ToString(afterE.GetValue("PerceivedType", ""), CultureInfo.InvariantCulture) != "document")
                                    throw new Exception("Newer third-party PerceivedType edit was overwritten.");
                            }
                        }

                        // 2c. Clean-PC .cin restoration (entire .cin key deleted cleanly)
                        using (RegistryKey clsClean = hkcu.CreateSubKey(regTestKeyName + @"\ClassesClean"))
                        {
                            CinAssociationSnapshot snapB = TsfHotSwapInterop.RegisterCinAssociation(clsClean, @"C:\Program Files\KeyKeyWin\runtime-1\KeyKeyPreferences.exe", null, null);
                            TsfHotSwapInterop.RestoreCinAssociation(clsClean, snapB);
                            if (clsClean.OpenSubKey("KeyKeyWin.CinFile", false) != null)
                                throw new Exception("KeyKeyWin.CinFile survived restore (case C).");
                            if (clsClean.OpenSubKey(".cin", false) != null)
                                throw new Exception("Clean-PC .cin key was not deleted (case C).");
                        }

                        // 2d. KeyKeyUIHost Run autorun registration and uninstall symmetry (unrelated Run entries preserved)
                        using (RegistryKey runSym = hkcu.CreateSubKey(regTestKeyName + @"\UiHostRunSymmetry"))
                        {
                            using (RegistryKey seedRun = runSym.CreateSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Run"))
                            {
                                seedRun.SetValue("UnrelatedApp", "\"C:\\Other\\app.exe\"");
                            }
                            TsfHotSwapInterop.RegisterUiHostAutorun(runSym, @"C:\Program Files\KeyKeyWin\runtime-1\KeyKeyUIHost.exe");
                            using (RegistryKey checkRun = runSym.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Run", false))
                            {
                                if (Convert.ToString(checkRun.GetValue("KeyKeyUIHost", ""), CultureInfo.InvariantCulture) != "\"C:\\Program Files\\KeyKeyWin\\runtime-1\\KeyKeyUIHost.exe\" --background")
                                    throw new Exception("RegisterUiHostAutorun did not write expected Run entry.");
                            }
                            TsfHotSwapInterop.RemoveUiHostAutorun(runSym);
                            using (RegistryKey afterRun = runSym.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Run", false))
                            {
                                if (afterRun.GetValue("KeyKeyUIHost", null) != null)
                                    throw new Exception("KeyKeyUIHost Run value survived RemoveUiHostAutorun.");
                                if (Convert.ToString(afterRun.GetValue("UnrelatedApp", ""), CultureInfo.InvariantCulture) != "\"C:\\Other\\app.exe\"")
                                    throw new Exception("Unrelated Run value was disturbed by RemoveUiHostAutorun.");
                            }
                        }

                        // 3 & 4. Explorer FileExts\.cin cache + Cross-SID User Profile Languages, InputMethodOverride & Sole-Language Fallback
                        const string tipClsid = TsfHotSwapInterop.TipClsidStr;
                        const string msQuick = TsfHotSwapInterop.MsQuickHkTipId;
                        const string msBopo = TsfHotSwapInterop.MsBopomofoTwTipId;

                        using (RegistryKey uHive = hkcu.CreateSubKey(regTestKeyName + @"\UserHive"))
                        {
                            using (RegistryKey feOw = uHive.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.cin\OpenWithProgids"))
                            {
                                feOw.SetValue("KeyKeyWin.CinFile", new byte[0]);
                                feOw.SetValue("LegacyCustomCinProgId", new byte[0]);
                            }
                            using (RegistryKey feOwl = uHive.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.cin\OpenWithList"))
                            {
                                feOwl.SetValue("a", "CinInstaller.exe");
                                feOwl.SetValue("b", "KeyKeyPreferences.exe");
                                feOwl.SetValue("MRUList", "ba");
                            }
                            using (RegistryKey feUc = uHive.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.cin\UserChoice"))
                            {
                                feUc.SetValue("ProgId", "KeyKeyWin.CinFile");
                            }
                            TsfHotSwapInterop.ClearUserExplorerCinCache(uHive);
                            using (RegistryKey feCheck = uHive.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.cin", false))
                            {
                                if (feCheck.OpenSubKey("UserChoice", false) != null)
                                    throw new Exception("Stale KeyKeyWin.CinFile UserChoice not removed.");
                                using (RegistryKey owC = feCheck.OpenSubKey("OpenWithProgids", false))
                                {
                                    if (owC.GetValue("KeyKeyWin.CinFile", null) != null || owC.GetValue("LegacyCustomCinProgId", null) == null)
                                        throw new Exception("FileExts OpenWithProgids cleanup failed.");
                                }
                                using (RegistryKey owlC = feCheck.OpenSubKey("OpenWithList", false))
                                {
                                    if (owlC.GetValue("b", null) != null || Convert.ToString(owlC.GetValue("MRUList", ""), CultureInfo.InvariantCulture) != "a")
                                        throw new Exception("FileExts OpenWithList cleanup failed.");
                                }
                            }

                            using (RegistryKey uTip = uHive.CreateSubKey(@"Software\Microsoft\CTF\TIP\" + tipClsid)) { }
                            using (RegistryKey up = uHive.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                up.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                                up.SetValue("InputMethodOverride", "0C04:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}");
                                using (RegistryKey enS = up.CreateSubKey("en-US")) { enS.SetValue("0409:00000409", 1); }
                                using (RegistryKey hkS = up.CreateSubKey("zh-Hant-HK")) { hkS.SetValue("0C04:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1); }
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(uHive, tipClsid, 1, 0, msQuick);
                            if (uHive.OpenSubKey(@"Software\Microsoft\CTF\TIP\" + tipClsid, false) != null)
                                throw new Exception("Per-user CTF TIP key survived cleanup.");
                            using (RegistryKey upAfter = uHive.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                if (upAfter.GetValue("InputMethodOverride", null) != null)
                                    throw new Exception("Dangling InputMethodOverride survived cleanup.");
                                string[] langsAfter = upAfter.GetValue("Languages", null) as string[];
                                if (langsAfter == null || langsAfter.Length != 1 || langsAfter[0] != "en-US")
                                    throw new Exception("Expected Languages=['en-US'].");
                                if (upAfter.OpenSubKey("zh-Hant-HK", false) != null)
                                    throw new Exception("Added zh-Hant-HK subkey survived cleanup.");
                            }
                        }

                        // 4b. Foreign-SID pre-removal sequence
                        using (RegistryKey uSole = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveSoleHk"))
                        {
                            using (RegistryKey upS = uSole.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upS.SetValue("Languages", new[] { "zh-Hant-HK", "zh-TW" }, RegistryValueKind.MultiString);
                                using (RegistryKey hkOnly = upS.CreateSubKey("zh-Hant-HK")) { hkOnly.SetValue("0C04:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1); }
                                using (RegistryKey twEmpty = upS.CreateSubKey("zh-TW")) { }
                            }
                            string[] preOwned = TsfHotSwapInterop.GetKeyKeyOwnedUserProfileLangSubKeys(uSole, tipClsid);
                            if (preOwned.Length != 1 || preOwned[0] != "zh-Hant-HK")
                                throw new Exception("Expected preOwned=['zh-Hant-HK'], got " + string.Join(",", preOwned));
                            using (RegistryKey hkDel = uSole.OpenSubKey(@"Control Panel\International\User Profile\zh-Hant-HK", true))
                            {
                                hkDel.DeleteValue("0C04:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", false);
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(uSole, tipClsid, 0, 0, msQuick, msBopo, "", preOwned);
                            using (RegistryKey hkAfter = uSole.OpenSubKey(@"Control Panel\International\User Profile\zh-Hant-HK", false))
                            {
                                if (hkAfter == null || hkAfter.GetValue(msQuick, null) == null)
                                    throw new Exception("Pre-removed zh-HK foreign user was not given Microsoft Quick fallback TIP.");
                                if (Convert.ToInt32(hkAfter.GetValue("TransientLangId", 0), CultureInfo.InvariantCulture) != 0x0404)
                                    throw new Exception("Pre-removed zh-HK fallback did not restore TransientLangId=0x0404.");
                            }
                            using (RegistryKey twAfter = uSole.OpenSubKey(@"Control Panel\International\User Profile\zh-TW", false))
                            {
                                if (twAfter != null && twAfter.GetValue(msBopo, null) != null)
                                    throw new Exception("Unrelated empty zh-TW subkey erroneously received fallback TIP.");
                            }
                        }

                        // 4c. Coexistence across uninstall: built-in MS Quick and modded XP Quick (Preload E0200404) survive untouched
                        using (RegistryKey uCoexist = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveCoexist"))
                        {
                            using (RegistryKey upC = uCoexist.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upC.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                                using (RegistryKey hkC = upC.CreateSubKey("zh-Hant-HK"))
                                {
                                    hkC.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                    hkC.SetValue(msQuick, 1, RegistryValueKind.DWord);
                                    hkC.SetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 2, RegistryValueKind.DWord);
                                }
                            }
                            using (RegistryKey plC = uCoexist.CreateSubKey(@"Keyboard Layout\Preload"))
                            {
                                plC.SetValue("1", "00000409");
                                plC.SetValue("2", "E0200404");
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(uCoexist, tipClsid, 0, 0, msQuick, msBopo);
                            using (RegistryKey hkCAfter = uCoexist.OpenSubKey(@"Control Panel\International\User Profile\zh-Hant-HK", false))
                            {
                                if (hkCAfter == null || hkCAfter.GetValue(msQuick, null) == null)
                                    throw new Exception("MS Quick did not survive KeyKey uninstall.");
                                if (hkCAfter.GetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", null) != null)
                                    throw new Exception("KeyKey 0404 TIP survived uninstall.");
                            }
                            using (RegistryKey plCAfter = uCoexist.OpenSubKey(@"Keyboard Layout\Preload", false))
                            {
                                if (plCAfter == null || Convert.ToString(plCAfter.GetValue("2", ""), CultureInfo.InvariantCulture) != "E0200404")
                                    throw new Exception("Modded XP Quick Preload E0200404 did not survive KeyKey uninstall.");
                            }
                        }

                        // 4d. Modded XP Quick only in Preload (E0200404) with zero other TIPs under zh-Hant-HK
                        using (RegistryKey uXpOnly = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveXpOnly"))
                        {
                            using (RegistryKey upX = uXpOnly.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upX.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                                using (RegistryKey hkX = upX.CreateSubKey("zh-Hant-HK"))
                                {
                                    hkX.SetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1, RegistryValueKind.DWord);
                                }
                            }
                            using (RegistryKey plX = uXpOnly.CreateSubKey(@"Keyboard Layout\Preload"))
                            {
                                plX.SetValue("1", "00000409");
                                plX.SetValue("2", "E0200404");
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(uXpOnly, tipClsid, 1, 0, msQuick, msBopo);
                            using (RegistryKey upXAfter = uXpOnly.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                string[] langsX = upXAfter.GetValue("Languages", null) as string[];
                                bool hasHkX = false;
                                if (langsX != null)
                                {
                                    for (int i = 0; i < langsX.Length; ++i)
                                        if (string.Equals(langsX[i], "zh-Hant-HK", StringComparison.OrdinalIgnoreCase)) hasHkX = true;
                                }
                                if (!hasHkX) throw new Exception("zh-Hant-HK was dropped from Languages despite modded XP Quick E0200404 in Preload.");
                            }
                            using (RegistryKey hkXAfter = uXpOnly.OpenSubKey(@"Control Panel\International\User Profile\zh-Hant-HK", false))
                            {
                                if (hkXAfter == null) throw new Exception("zh-Hant-HK was pruned despite modded XP Quick E0200404 in Preload.");
                                if (hkXAfter.GetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", null) != null)
                                    throw new Exception("KeyKey 0404 TIP survived XP-only uninstall.");
                                if (hkXAfter.GetValue(msQuick, null) != null)
                                    throw new Exception("Unexpected MS Quick fallback added when modded XP Quick E0200404 already exists.");
                            }
                            using (RegistryKey plXAfter = uXpOnly.OpenSubKey(@"Keyboard Layout\Preload", false))
                            {
                                if (plXAfter == null || Convert.ToString(plXAfter.GetValue("2", ""), CultureInfo.InvariantCulture) != "E0200404")
                                    throw new Exception("Modded XP Quick Preload E0200404 did not survive XP-only KeyKey uninstall.");
                            }
                        }

                        // 4e. Rotated per-runtime KeyKey CLSID ({B87C6A12-3D49-4F52-...}) cleanly detected and removed
                        const string rotClsid = "{B87C6A12-3D49-4F52-9A3D-1F8E7B42C605}";
                        const string rotTipId = "0404:" + rotClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}";
                        using (RegistryKey uRot = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveRotatedClsid"))
                        {
                            using (RegistryKey rotTipK = uRot.CreateSubKey(@"Software\Microsoft\CTF\TIP\" + rotClsid)) { }
                            using (RegistryKey upR = uRot.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upR.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                                upR.SetValue("InputMethodOverride", rotTipId);
                                using (RegistryKey hkR = upR.CreateSubKey("zh-Hant-HK"))
                                {
                                    hkR.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                    hkR.SetValue(msQuick, 1, RegistryValueKind.DWord);
                                    hkR.SetValue(rotTipId, 2, RegistryValueKind.DWord);
                                }
                            }
                            using (RegistryKey plR = uRot.CreateSubKey(@"Keyboard Layout\Preload"))
                            {
                                plR.SetValue("1", "00000409");
                                plR.SetValue("2", "E0200404");
                            }
                            string[] rotOwned = TsfHotSwapInterop.GetKeyKeyOwnedUserProfileLangSubKeys(uRot, tipClsid);
                            if (rotOwned.Length != 1 || rotOwned[0] != "zh-Hant-HK")
                                throw new Exception("Case 4e: Expected rotated CLSID owned=['zh-Hant-HK'], got " + string.Join(",", rotOwned));
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(uRot, tipClsid, 0, 0, msQuick, msBopo);
                            if (uRot.OpenSubKey(@"Software\Microsoft\CTF\TIP\" + rotClsid, false) != null)
                                throw new Exception("Case 4e: Rotated CTF TIP subkey survived uninstall.");
                            using (RegistryKey upRAfter = uRot.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                if (upRAfter.GetValue("InputMethodOverride", null) != null)
                                    throw new Exception("Case 4e: Rotated InputMethodOverride survived uninstall.");
                                using (RegistryKey hkRAfter = upRAfter.OpenSubKey("zh-Hant-HK", false))
                                {
                                    if (hkRAfter == null || hkRAfter.GetValue(msQuick, null) == null)
                                        throw new Exception("Case 4e: MS Quick did not survive rotated CLSID uninstall.");
                                    if (hkRAfter.GetValue(rotTipId, null) != null)
                                        throw new Exception("Case 4e: Rotated KeyKey TIP value survived uninstall.");
                                }
                            }
                            using (RegistryKey plRAfter = uRot.OpenSubKey(@"Keyboard Layout\Preload", false))
                            {
                                if (plRAfter == null || Convert.ToString(plRAfter.GetValue("2", ""), CultureInfo.InvariantCulture) != "E0200404")
                                    throw new Exception("Case 4e: XP Quick Preload E0200404 did not survive rotated CLSID uninstall.");
                            }
                        }

                        // 4f. Mirror-only non-KeyKey TIP must prevent pruning an installer-added HK profile.
                        using (RegistryKey uMir = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveMirrorTip"))
                        {
                            using (RegistryKey upM = uMir.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upM.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                                using (RegistryKey enM = upM.CreateSubKey("en-US")) { enM.SetValue("0409:00000409", 1); }
                                using (RegistryKey hkM = upM.CreateSubKey("zh-Hant-HK"))
                                {
                                    hkM.SetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1);
                                }
                            }
                            using (RegistryKey mirHk = uMir.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-HK"))
                            {
                                mirHk.SetValue(msQuick, 1);
                                mirHk.SetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1);
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(uMir, tipClsid, 1, 0, msQuick, msBopo);
                            using (RegistryKey upMAfter = uMir.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                string[] langsM = upMAfter.GetValue("Languages", null) as string[];
                                if (langsM == null || langsM.Length != 2 || !string.Equals(langsM[1], "zh-Hant-HK", StringComparison.OrdinalIgnoreCase))
                                    throw new Exception("Case 4f: Mirror-only non-KeyKey TIP failed to prevent zh-Hant-HK pruning.");
                            }
                            using (RegistryKey mirHkAfter = uMir.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-HK", false))
                            {
                                if (mirHkAfter == null || mirHkAfter.GetValue(msQuick, null) == null)
                                    throw new Exception("Case 4f: Mirror non-KeyKey TIP was deleted!");
                                if (mirHkAfter.GetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", null) != null)
                                    throw new Exception("Case 4f: Mirror KeyKey TIP survived cleanup!");
                            }
                        }

                        // 4g. Native teardown deleted existing user-owned zh-Hant-HK subkey and Languages membership:
                        //     preRemovedLangSubKeys + preTearDownLanguages must restore zh-Hant-HK in original order
                        //     with TransientLangId=0x0404 + fallback TIP; whereas addedZhHk=1 with en-US still prunes cleanly.
                        using (RegistryKey uLost = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveTeardownDeletedHk"))
                        {
                            using (RegistryKey upL = uLost.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upL.SetValue("Languages", new[] { "en-US" }, RegistryValueKind.MultiString);
                                using (RegistryKey enL = upL.CreateSubKey("en-US")) { enL.SetValue("0409:00000409", 1); }
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(
                                uLost, tipClsid, 0, 0, msQuick, msBopo, "",
                                new[] { "zh-Hant-HK" }, null, new[] { "zh-Hant-HK", "en-US" });
                            using (RegistryKey upLAfter = uLost.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                string[] langsL = upLAfter.GetValue("Languages", null) as string[];
                                if (langsL == null || langsL.Length != 2 || langsL[0] != "zh-Hant-HK" || langsL[1] != "en-US")
                                    throw new Exception("Case 4g: Expected restored Languages=['zh-Hant-HK','en-US'], got " + (langsL == null ? "null" : string.Join(",", langsL)));
                                using (RegistryKey hkLAfter = upLAfter.OpenSubKey("zh-Hant-HK", false))
                                {
                                    if (hkLAfter == null)
                                        throw new Exception("Case 4g: Expected recreated zh-Hant-HK subkey.");
                                    object tId = hkLAfter.GetValue("TransientLangId", null);
                                    if (tId == null || Convert.ToInt32(tId, CultureInfo.InvariantCulture) != 0x0404)
                                        throw new Exception("Case 4g: Missing TransientLangId=0x0404 on restored zh-Hant-HK subkey.");
                                    if (hkLAfter.GetValue(msQuick, null) == null)
                                        throw new Exception("Case 4g: Missing fallback MS Quick TIP on restored zh-Hant-HK subkey.");
                                }
                            }
                        }
                        using (RegistryKey uPruneDel = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveAddedHkPreDeleted"))
                        {
                            using (RegistryKey upP = uPruneDel.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upP.SetValue("Languages", new[] { "en-US" }, RegistryValueKind.MultiString);
                                using (RegistryKey enP = upP.CreateSubKey("en-US")) { enP.SetValue("0409:00000409", 1); }
                            }
                            using (RegistryKey mirP = uPruneDel.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-HK"))
                            {
                                mirP.SetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1);
                            }
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(
                                uPruneDel, tipClsid, 1, 0, msQuick, msBopo, "",
                                new[] { "zh-Hant-HK" }, null, new[] { "en-US", "zh-Hant-HK" });
                            using (RegistryKey upPAfter = uPruneDel.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                string[] langsP = upPAfter.GetValue("Languages", null) as string[];
                                if (langsP == null || langsP.Length != 1 || langsP[0] != "en-US")
                                    throw new Exception("Case 4g (addedZhHk=1): Unexpectedly re-added zh-Hant-HK to Languages.");
                                if (upPAfter.OpenSubKey("zh-Hant-HK", false) != null)
                                    throw new Exception("Case 4g (addedZhHk=1): Unexpectedly created zh-Hant-HK subkey.");
                            }
                            if (uPruneDel.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-HK", false) != null)
                                throw new Exception("Case 4g (addedZhHk=1): Leftover mirror zh-Hant-HK subkey survived pruning.");
                        }

                        // 4h. Orphaned mirror zh-Hant-HK subkey not present in Languages or preTearDownLanguages
                        //     must NOT be added to Languages or given a fallback TIP (even when addedZhHk == 0).
                        using (RegistryKey uOrphan = hkcu.CreateSubKey(regTestKeyName + @"\UserHiveOrphanMirrorHk"))
                        {
                            using (RegistryKey upO = uOrphan.CreateSubKey(@"Control Panel\International\User Profile"))
                            {
                                upO.SetValue("Languages", new[] { "en-US" }, RegistryValueKind.MultiString);
                                using (RegistryKey enO = upO.CreateSubKey("en-US")) { enO.SetValue("0409:00000409", 1); }
                            }
                            using (RegistryKey mirO = uOrphan.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-HK"))
                            {
                                mirO.SetValue("0404:" + tipClsid + "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}", 1);
                            }
                            string[] orphanOwned = TsfHotSwapInterop.GetKeyKeyOwnedUserProfileLangSubKeys(uOrphan, tipClsid);
                            TsfHotSwapInterop.RepairKeyKeyUserHiveLanguageState(
                                uOrphan, tipClsid, 0, 0, msQuick, msBopo, "",
                                orphanOwned, null, new[] { "en-US" });
                            using (RegistryKey upOAfter = uOrphan.OpenSubKey(@"Control Panel\International\User Profile", false))
                            {
                                string[] langsO = upOAfter.GetValue("Languages", null) as string[];
                                if (langsO == null || langsO.Length != 1 || langsO[0] != "en-US")
                                    throw new Exception("Case 4h: Orphaned mirror zh-Hant-HK was erroneously activated into Languages: " + (langsO == null ? "null" : string.Join(",", langsO)));
                                if (upOAfter.OpenSubKey("zh-Hant-HK", false) != null)
                                    throw new Exception("Case 4h: Orphaned mirror zh-Hant-HK erroneously created primary subkey / fallback TIP.");
                            }
                            if (uOrphan.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-HK", false) != null)
                                throw new Exception("Case 4h: Empty KeyKey-only orphaned mirror zh-Hant-HK subkey was not cleaned up.");
                        }
                    }
                    finally
                    {
                        try { hkcu.DeleteSubKeyTree(regTestKeyName, false); } catch { }
                    }

                    // 5 & 6. MoveFileExDeleteOnReboot IntPtr.Zero contract + live mapped DLL & running EXE immediate InstallDir removal
                    string selfDir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location) ?? "";
                    string helperDllPath = Path.Combine(selfDir, "KeyKeyPhraseHelper.dll");
                    if (!File.Exists(helperDllPath))
                        throw new Exception("KeyKeyPhraseHelper.dll not found next to KeyKeyUninstall.exe for locked-DLL uninstall regression test: " + helperDllPath);

                    MethodInfo mDel = typeof(PendingFileOps).GetMethod("MoveFileExDeleteOnReboot");
                    if (mDel == null || mDel.GetParameters()[1].ParameterType != typeof(IntPtr))
                        throw new Exception("MoveFileExDeleteOnReboot parameter 1 must be System.IntPtr.");

                    string lockBase = Path.Combine(Path.GetTempPath(), "kk_uninst_lock_" + Guid.NewGuid().ToString("N"));
                    string simInstall = Path.Combine(lockBase, "KeyKeyWin");
                    string simRt = Path.Combine(simInstall, "runtime-20261215-054207");
                    string simQBase = Path.Combine(lockBase, "QuarantineBase");
                    IntPtr hMod = IntPtr.Zero;
                    Process waitProc = null;
                    try
                    {
                        Directory.CreateDirectory(simRt);
                        Directory.CreateDirectory(simQBase);
                        string probeFile = Path.Combine(lockBase, "reboot_probe.tmp");
                        File.WriteAllText(probeFile, "probe", new UTF8Encoding(false));
                        if (!isElevSelfTest)
                        {
                            bool okProbe = PendingFileOps.MoveFileExDeleteOnReboot(probeFile, IntPtr.Zero, 0x4);
                            int probeErr = Marshal.GetLastWin32Error();
                            if (okProbe || probeErr == 3 || probeErr != 5)
                            {
                                throw new Exception("Expected non-admin MoveFileExDeleteOnReboot(IntPtr.Zero, 0x4) to reach Session Manager (Win32 error 5, never 3); got ok=" + okProbe + " err=" + probeErr);
                            }
                        }
                        try { File.Delete(probeFile); } catch { }

                        // Verify ABI struct layouts and process-architecture classifier across all 4 matrix states
                        // (on Windows 11 ARM64, .NET Framework 4.8.1 runs /platform:anycpu EXEs as emulated x64
                        // by default unless opted in, and IsWow64Process2 returns procMachine=0 for both native
                        // ARM64 and emulated x64; ProcessMachineTypeInfo / GetSystemInfo distinguishes them accurately).
                        if (Marshal.SizeOf(typeof(SelfTestNative.PROCESS_MACHINE_INFORMATION)) != 8)
                            throw new Exception("Unexpected PROCESS_MACHINE_INFORMATION marshaled size: " + Marshal.SizeOf(typeof(SelfTestNative.PROCESS_MACHINE_INFORMATION)));
                        int expectedSysInfoSize = (IntPtr.Size == 8) ? 48 : 36;
                        if (Marshal.SizeOf(typeof(SelfTestNative.SYSTEM_INFO)) != expectedSysInfoSize)
                            throw new Exception("Unexpected SYSTEM_INFO marshaled size: " + Marshal.SizeOf(typeof(SelfTestNative.SYSTEM_INFO)) + " (expected " + expectedSysInfoSize + ")");
                        if (!SelfTestNative.IsNativeArm64ProcessMachine(true, SelfTestNative.ImageFileMachineArm64, SelfTestNative.ProcessorArchitectureAmd64))
                            throw new Exception("IsNativeArm64ProcessMachine failed for native ARM64 (0xAA64).");
                        if (SelfTestNative.IsNativeArm64ProcessMachine(true, SelfTestNative.ImageFileMachineAmd64, SelfTestNative.ProcessorArchitectureArm64))
                            throw new Exception("IsNativeArm64ProcessMachine misclassified emulated x64 (0x8664) as native ARM64.");
                        if (SelfTestNative.IsNativeArm64ProcessMachine(true, SelfTestNative.ImageFileMachineI386, SelfTestNative.ProcessorArchitectureArm64))
                            throw new Exception("IsNativeArm64ProcessMachine misclassified WOW64 x86 (0x014C) as native ARM64.");
                        if (!SelfTestNative.IsNativeArm64ProcessMachine(false, 0, SelfTestNative.ProcessorArchitectureArm64))
                            throw new Exception("IsNativeArm64ProcessMachine fallback failed for PROCESSOR_ARCHITECTURE_ARM64 (12).");
                        if (SelfTestNative.IsNativeArm64ProcessMachine(false, 0, SelfTestNative.ProcessorArchitectureAmd64))
                            throw new Exception("IsNativeArm64ProcessMachine fallback misclassified PROCESSOR_ARCHITECTURE_AMD64 (9) as native ARM64.");
                        if (SelfTestNative.IsNativeArm64ProcessMachine(false, SelfTestNative.ImageFileMachineArm64, SelfTestNative.ProcessorArchitectureAmd64))
                            throw new Exception("IsNativeArm64ProcessMachine fallback must ignore unpopulated procMachine when hasProcMachineInfo=false.");

                        string selX64 = SelfTestNative.SelectLockTestDllPath(selfDir, helperDllPath, false);
                        if (!string.Equals(selX64, helperDllPath, StringComparison.OrdinalIgnoreCase))
                            throw new Exception("SelectLockTestDllPath(isNativeArm64=false) did not return KeyKeyPhraseHelper.dll: " + selX64);
                        string simArmDir = Path.Combine(lockBase, "arm64_sel_with_sib");
                        string simNoArmDir = Path.Combine(lockBase, "arm64_sel_no_sib");
                        Directory.CreateDirectory(simArmDir);
                        Directory.CreateDirectory(simNoArmDir);
                        string fakeArmSib = Path.Combine(simArmDir, "KeyKeyTSF_arm64.dll");
                        File.WriteAllText(fakeArmSib, "arm64", new UTF8Encoding(false));
                        if (!string.Equals(SelfTestNative.SelectLockTestDllPath(simArmDir, helperDllPath, true), fakeArmSib, StringComparison.OrdinalIgnoreCase))
                            throw new Exception("SelectLockTestDllPath(isNativeArm64=true) did not prefer sibling KeyKeyTSF_arm64.dll.");
                        string expectedSysFallback = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "version.dll");
                        if (!string.Equals(SelfTestNative.SelectLockTestDllPath(simNoArmDir, helperDllPath, true), expectedSysFallback, StringComparison.OrdinalIgnoreCase))
                            throw new Exception("SelectLockTestDllPath(isNativeArm64=true) did not fall back to System32\\version.dll when KeyKeyTSF_arm64.dll is absent.");

                        bool liveIsNativeArm64 = SelfTestNative.IsCurrentProcessNativeArm64();
                        if (!TsfHotSwapInterop.IsHostArm64() && liveIsNativeArm64)
                            throw new Exception("IsCurrentProcessNativeArm64() unexpectedly returned true on a non-ARM64 host.");
                        string lockTestSrcDll = SelfTestNative.SelectLockTestDllPath(
                            selfDir, helperDllPath, liveIsNativeArm64);
                        if (!liveIsNativeArm64)
                        {
                            if (!string.Equals(lockTestSrcDll, helperDllPath, StringComparison.OrdinalIgnoreCase))
                                throw new Exception("Expected KeyKeyPhraseHelper.dll for non-native-ARM64 process, got: " + lockTestSrcDll);
                        }
                        else
                        {
                            if (string.Equals(lockTestSrcDll, helperDllPath, StringComparison.OrdinalIgnoreCase) || !File.Exists(lockTestSrcDll))
                                throw new Exception("Expected existing ARM64 DLL for native-ARM64 process, got: " + lockTestSrcDll);
                        }
                        string simDll = Path.Combine(simRt, "KeyKeyTSF64.dll");
                        string simExe = Path.Combine(simInstall, "KeyKeyUninstall.exe");
                        string simKlm = Path.Combine(simRt, "KeyKeyLexicon.klm");
                        File.Copy(lockTestSrcDll, simDll, true);
                        File.Copy(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "ping.exe"), simExe, true);
                        File.WriteAllText(simKlm, "klm", new UTF8Encoding(false));

                        hMod = SelfTestNative.LoadLibraryW(simDll);
                        if (hMod == IntPtr.Zero)
                            throw new Exception("LoadLibraryW failed on simulated DLL: Win32 " + Marshal.GetLastWin32Error());
                        if (SelfTestNative.GetModuleHandleW(simDll) != hMod)
                            throw new Exception("GetModuleHandleW(simDll) did not match LoadLibraryW handle while mapped.");
                        waitProc = Process.Start(new ProcessStartInfo
                        {
                            FileName = simExe,
                            Arguments = "127.0.0.1 -n 6",
                            UseShellExecute = false,
                            CreateNoWindow = true
                        });
                        Thread.Sleep(250);
                        if (waitProc == null || waitProc.HasExited)
                            throw new Exception("Simulated running KeyKeyUninstall.exe exited prematurely before lock test.");

                        RemoveInstallTreeResult treeRes = TsfHotSwapInterop.RemoveKeyKeyInstallTree(simInstall, simQBase, "", false, true);
                        if (Directory.Exists(simInstall) || !treeRes.InstallDirRemoved)
                            throw new Exception("RemoveKeyKeyInstallTree failed to delete InstallDir immediately while DLL was mapped and EXE was running.");
                        if (string.IsNullOrWhiteSpace(treeRes.QuarantineDir) || !Directory.Exists(treeRes.QuarantineDir))
                            throw new Exception("RemoveKeyKeyInstallTree did not return an existing QuarantineDir for locked binaries.");
                        string[] qFiles = Directory.GetFiles(treeRes.QuarantineDir);
                        if (qFiles.Length != 2)
                            throw new Exception("Expected 2 quarantined locked binaries (DLL + EXE), got " + qFiles.Length);
                        string lockedDll = null;
                        for (int qi = 0; qi < qFiles.Length; ++qi)
                        {
                            if (Path.GetFileName(qFiles[qi]).IndexOf("KeyKeyTSF64.dll", StringComparison.OrdinalIgnoreCase) >= 0)
                            {
                                lockedDll = qFiles[qi];
                                break;
                            }
                        }

                        bool freeOk = SelfTestNative.FreeLibrary(hMod);
                        int freeErr = freeOk ? 0 : Marshal.GetLastWin32Error();
                        hMod = IntPtr.Zero;
                        bool waitExited = false;
                        try { if (!waitProc.HasExited) waitProc.Kill(); } catch { }
                        try { waitExited = waitProc.WaitForExit(5000); } catch { }
                        waitProc.Dispose();
                        waitProc = null;

                        Stopwatch qSweepSw = Stopwatch.StartNew();
                        long qSweepResult = freeOk
                            ? RetryUntilCleared(
                                () => TsfHotSwapInterop.SweepStaleQuarantineDirectories(simQBase, null, false),
                                () => Directory.Exists(treeRes.QuarantineDir),
                                10000,
                                100)
                            : -1;
                        if (!freeOk || qSweepResult < 0)
                        {
                            long elapsedMs = (qSweepResult >= 0) ? qSweepResult : qSweepSw.ElapsedMilliseconds;
                            IntPtr hSimDll = SelfTestNative.GetModuleHandleW(simDll);
                            IntPtr hLockedDll = !string.IsNullOrEmpty(lockedDll) ? SelfTestNative.GetModuleHandleW(lockedDll) : IntPtr.Zero;
                            throw new Exception(
                                "SweepStaleQuarantineDirectories failed to remove unlocked quarantine dir (" +
                                "freeOk=" + freeOk +
                                ", freeErr=" + freeErr +
                                ", modSimDll=0x" + hSimDll.ToInt64().ToString("X", CultureInfo.InvariantCulture) +
                                ", modLockedDll=0x" + hLockedDll.ToInt64().ToString("X", CultureInfo.InvariantCulture) +
                                ", waitExited=" + waitExited +
                                ", elapsedMs=" + elapsedMs +
                                ", diag=" + FormatResidualDirectoryDiagnostics(treeRes.QuarantineDir) + ").");
                        }

                        // 6b. Cross-drive quarantine root resolution, dedicated outer container cleanup & failure fallback
                        string qSame = TsfHotSwapInterop.ResolveQuarantineBaseDir(@"C:\Program Files\KeyKeyWin", "", @"C:\Windows\Temp");
                        if (!string.Equals(qSame, @"C:\Windows\Temp", StringComparison.OrdinalIgnoreCase))
                            throw new Exception("Expected same-volume quarantine 'C:\\Windows\\Temp', got '" + qSame + "'");
                        string qCross = TsfHotSwapInterop.ResolveQuarantineBaseDir(@"C:\Apps\KeyKeyWin", "", @"Z:\Windows\Temp");
                        if (!string.Equals(qCross, @"C:\KeyKeyWin-PendingDelete", StringComparison.OrdinalIgnoreCase))
                            throw new Exception("Expected cross-volume quarantine 'C:\\KeyKeyWin-PendingDelete', got '" + qCross + "'");
                        string qExpl = TsfHotSwapInterop.ResolveQuarantineBaseDir(@"C:\Apps\KeyKeyWin", @"E:\CustomQ", @"Z:\Windows\Temp");
                        if (!string.Equals(qExpl, @"E:\CustomQ", StringComparison.OrdinalIgnoreCase))
                            throw new Exception("Expected explicit quarantine 'E:\\CustomQ', got '" + qExpl + "'");
                        string qUnc = TsfHotSwapInterop.ResolveQuarantineBaseDir(@"\\server\share\KeyKeyWin", "", @"C:\Windows\Temp");
                        if (!string.Equals(qUnc, @"C:\Windows\Temp", StringComparison.OrdinalIgnoreCase))
                            throw new Exception("Expected UNC fallback quarantine 'C:\\Windows\\Temp', got '" + qUnc + "'");

                        string simDedBase = Path.Combine(lockBase, "KeyKeyWin-PendingDelete");
                        string simDedChild = TsfHotSwapInterop.CreateProtectedQuarantineChildDirectory(simDedBase, false);
                        if (!Directory.Exists(simDedChild))
                            throw new Exception("CreateProtectedQuarantineChildDirectory did not create dedicated child dir.");
                        long dedSweepMs = RetryUntilCleared(
                            () => TsfHotSwapInterop.SweepStaleQuarantineDirectories(simDedBase, null, false),
                            () => Directory.Exists(simDedChild) || Directory.Exists(simDedBase),
                            10000,
                            100);
                        if (dedSweepMs < 0)
                        {
                            string dedDiagTarget = Directory.Exists(simDedBase) ? simDedBase : simDedChild;
                            throw new Exception(
                                "SweepStaleQuarantineDirectories failed to remove empty outer KeyKeyWin-PendingDelete container (" +
                                "diag=" + FormatResidualDirectoryDiagnostics(dedDiagTarget) + ").");
                        }

                        // 6c. Child directory junction skip (CWE-59, literal %USERNAME% path via FSCTL_SET_REPARSE_POINT) & untrusted pre-created owner rejection (CWE-282)
                        string juncLitBase = Path.Combine(lockBase, "Junc%USERNAME%Lit");
                        string victimDir = Path.Combine(juncLitBase, "JunctionVictim");
                        Directory.CreateDirectory(victimDir);
                        string victimFile = Path.Combine(victimDir, "keep.txt");
                        File.WriteAllText(victimFile, "secret", new UTF8Encoding(false));
                        string juncOuter = Path.Combine(juncLitBase, "KeyKeyWin-PendingDelete");
                        Directory.CreateDirectory(juncOuter);
                        string juncChild = Path.Combine(juncOuter, "KeyKeyWin-PendingDelete-junc");
                        try
                        {
                            SelfTestNative.CreateJunction(juncChild, victimDir);
                            if ((File.GetAttributes(juncChild) & FileAttributes.ReparsePoint) == 0 || !File.Exists(Path.Combine(juncChild, "keep.txt")))
                                throw new Exception("Failed to create or resolve literal-path test directory junction via FSCTL_SET_REPARSE_POINT.");
                            TsfHotSwapInterop.SweepStaleQuarantineDirectories(juncOuter, null, false);
                            if (!File.Exists(victimFile))
                                throw new Exception("SweepStaleQuarantineDirectories traversed child junction and deleted victim file!");
                            if (!Directory.Exists(juncChild))
                                throw new Exception("SweepStaleQuarantineDirectories did not skip child directory junction.");
                        }
                        finally
                        {
                            try { if (Directory.Exists(juncChild)) Directory.Delete(juncChild, false); } catch { }
                            try { if (Directory.Exists(juncOuter)) Directory.Delete(juncOuter, false); } catch { }
                        }

                        if (!isElevSelfTest)
                        {
                            string untrustedOuter = Path.Combine(lockBase, "KeyKeyWin-PendingDelete");
                            Directory.CreateDirectory(untrustedOuter);
                            bool ownerRejected = false;
                            try
                            {
                                TsfHotSwapInterop.CreateProtectedQuarantineChildDirectory(untrustedOuter, true);
                            }
                            catch (UnauthorizedAccessException)
                            {
                                ownerRejected = true;
                            }
                            finally
                            {
                                try { if (Directory.Exists(untrustedOuter)) Directory.Delete(untrustedOuter, false); } catch { }
                            }
                            if (!ownerRejected)
                                throw new Exception("CreateProtectedQuarantineChildDirectory failed to reject pre-created non-admin-owned KeyKeyWin-PendingDelete.");

                            string untrustedSweepOuter = Path.Combine(lockBase, "KeyKeyWin-PendingDelete");
                            string untrustedSweepChild = Path.Combine(untrustedSweepOuter, "KeyKeyWin-PendingDelete-untrusted");
                            string untrustedSweepFile = Path.Combine(untrustedSweepChild, "keep.txt");
                            Directory.CreateDirectory(untrustedSweepChild);
                            File.WriteAllText(untrustedSweepFile, "keep", new UTF8Encoding(false));
                            try
                            {
                                TsfHotSwapInterop.SweepStaleQuarantineDirectories(untrustedSweepOuter, null, true);
                                if (!File.Exists(untrustedSweepFile) || !Directory.Exists(untrustedSweepChild) || !Directory.Exists(untrustedSweepOuter))
                                    throw new Exception("SweepStaleQuarantineDirectories modified or deleted untrusted non-admin-owned KeyKeyWin-PendingDelete tree.");
                            }
                            finally
                            {
                                try { if (Directory.Exists(untrustedSweepOuter)) Directory.Delete(untrustedSweepOuter, true); } catch { }
                            }

                            string sharedParent = Path.Combine(lockBase, "SharedTempSim");
                            string untrustedSharedChild = Path.Combine(sharedParent, "KeyKeyWin-PendingDelete-untrusted");
                            string untrustedSharedFile = Path.Combine(untrustedSharedChild, "keep2.txt");
                            Directory.CreateDirectory(untrustedSharedChild);
                            File.WriteAllText(untrustedSharedFile, "keep2", new UTF8Encoding(false));
                            try
                            {
                                TsfHotSwapInterop.SweepStaleQuarantineDirectories(sharedParent, null, true);
                                if (!File.Exists(untrustedSharedFile) || !Directory.Exists(untrustedSharedChild))
                                    throw new Exception("SweepStaleQuarantineDirectories modified or deleted untrusted non-admin-owned child under shared temp parent.");
                            }
                            finally
                            {
                                try { if (Directory.Exists(sharedParent)) Directory.Delete(sharedParent, true); } catch { }
                            }
                        }

                        string badQFile = Path.Combine(lockBase, "blocked_qbase.tmp");
                        File.WriteAllText(badQFile, "x", new UTF8Encoding(false));
                        string simInstallFail = Path.Combine(lockBase, "KeyKeyWinFailQ");
                        Directory.CreateDirectory(simInstallFail);
                        string lockedFile = Path.Combine(simInstallFail, "locked.bin");
                        using (FileStream lockFs = File.Open(lockedFile, FileMode.Create, FileAccess.ReadWrite, FileShare.None))
                        {
                            var qWarnings = new List<string>();
                            RemoveInstallTreeResult failRes = TsfHotSwapInterop.RemoveKeyKeyInstallTree(
                                simInstallFail, badQFile, "", false, true, w => qWarnings.Add(w));
                            if (!string.IsNullOrWhiteSpace(failRes.QuarantineDir))
                                throw new Exception("Expected empty QuarantineDir when quarantine base creation fails.");
                            if (failRes.InstallDirRemoved || !Directory.Exists(simInstallFail))
                                throw new Exception("Expected InstallDir to remain for Pass 3 reboot fallback when locked file cannot be quarantined.");
                            if (qWarnings.Count < 1)
                                throw new Exception("Expected warning when quarantine base creation falls back to Pass 3.");
                        }
                    }
                    finally
                    {
                        if (hMod != IntPtr.Zero) SelfTestNative.FreeLibrary(hMod);
                        if (waitProc != null)
                        {
                            try { if (!waitProc.HasExited) waitProc.Kill(); } catch { }
                            try { waitProc.WaitForExit(5000); } catch { }
                            waitProc.Dispose();
                        }
                        try { if (Directory.Exists(lockBase)) DeleteDirectoryWithRetry(lockBase, 3000, 100); } catch { }
                    }

                    // 6d. Deterministic bounded-retry & Win32 residual lock diagnostics verification
                    //     (transient OS lock released mid-retry + persistent lock timeout diagnostics).
                    string transientDir = Path.Combine(isolatedDir, "TransientLockRetrySim");
                    Directory.CreateDirectory(transientDir);
                    FileStream transientFs = new FileStream(
                        Path.Combine(transientDir, "transient_lock.tmp"),
                        FileMode.Create, FileAccess.ReadWrite, FileShare.Read);
                    Exception releaseThreadEx = null;
                    Thread releaser = null;
                    try
                    {
                        releaser = new Thread(delegate()
                        {
                            try
                            {
                                Thread.Sleep(150);
                                transientFs.Dispose();
                            }
                            catch (Exception ex)
                            {
                                releaseThreadEx = ex;
                            }
                        });
                        releaser.IsBackground = true;
                        releaser.Start();
                        DeleteDirectoryWithRetry(transientDir, 10000, 50);
                        if (!releaser.Join(5000))
                            throw new Exception("Transient lock releaser thread did not finish within 5000ms.");
                        if (releaseThreadEx != null)
                            throw new Exception("Transient lock releaser thread failed: " + releaseThreadEx.Message);
                        if (Directory.Exists(transientDir))
                            throw new Exception("DeleteDirectoryWithRetry left transientDir behind after lock release.");
                    }
                    finally
                    {
                        if (releaser != null && releaser.IsAlive)
                        {
                            try { releaser.Join(1000); } catch { }
                        }
                        try { transientFs.Dispose(); } catch { }
                    }

                    string diagDir = Path.Combine(isolatedDir, "PersistentLockDiagSim");
                    Directory.CreateDirectory(diagDir);
                    using (var lockFs = new FileStream(
                        Path.Combine(diagDir, "persistent_lock.tmp"),
                        FileMode.Create, FileAccess.ReadWrite, FileShare.Read))
                    {
                        int timeoutAttempts = 0;
                        long timeoutResult = RetryUntilCleared(
                            () =>
                            {
                                timeoutAttempts++;
                                try { Directory.Delete(diagDir, true); }
                                catch (IOException) { }
                                catch (UnauthorizedAccessException) { }
                            },
                            () => Directory.Exists(diagDir),
                            120,
                            30);
                        if (timeoutResult != -1 || timeoutAttempts < 2 || !Directory.Exists(diagDir))
                            throw new Exception("RetryUntilCleared did not time out cleanly under persistent lock (result=" + timeoutResult + ", attempts=" + timeoutAttempts + ").");

                        string diag = FormatResidualDirectoryDiagnostics(diagDir);
                        if (diag.IndexOf("persistent_lock.tmp", StringComparison.OrdinalIgnoreCase) < 0 ||
                            diag.IndexOf("openErr=32", StringComparison.Ordinal) < 0 ||
                            diag.IndexOf("delErr=32", StringComparison.Ordinal) < 0 ||
                            diag.IndexOf("rmDirErr=145", StringComparison.Ordinal) < 0)
                        {
                            throw new Exception("FormatResidualDirectoryDiagnostics missing expected lock details: " + diag);
                        }

                        bool diagIoThrew = false;
                        try
                        {
                            DeleteDirectoryWithRetry(diagDir, 60, 20);
                        }
                        catch (IOException ex)
                        {
                            diagIoThrew = true;
                            if (ex.Message.IndexOf("persistent_lock.tmp", StringComparison.OrdinalIgnoreCase) < 0 ||
                                ex.Message.IndexOf("delErr=32", StringComparison.Ordinal) < 0)
                            {
                                throw new Exception("DeleteDirectoryWithRetry IOException missing diagnostic lock details: " + ex.Message);
                            }
                        }
                        if (!diagIoThrew)
                            throw new Exception("DeleteDirectoryWithRetry unexpectedly succeeded on a persistently locked directory.");
                    }
                    DeleteDirectoryWithRetry(diagDir, 10000, 50);
                    if (Directory.Exists(diagDir))
                        throw new Exception("DeleteDirectoryWithRetry failed to remove unlocked diagDir.");

                    // 7. Verify SweepStaleUninstStagingAndSweeperFiles strict Admin ACL + non-recursive guard (CWE-282/CWE-367)
                    //    and TryTransferTreeOwnerToSid SeRestorePrivilege ownership transfer helper.
                    string sweepTestRoot = Path.Combine(isolatedDir, "SweepStageGuard");
                    string untrustedUninst = Path.Combine(sweepTestRoot, "KeyKeyWin-Uninst-untrusted");
                    string untrustedSweep = Path.Combine(sweepTestRoot, "KeyKeyWin-Sweep-untrusted");
                    string staleSweepNonRec = Path.Combine(sweepTestRoot, "KeyKeyWin-Sweep-stale");
                    string staleSweepNested = Path.Combine(staleSweepNonRec, "nested_keep");
                    string staleSweepClean = Path.Combine(sweepTestRoot, "KeyKeyWin-Sweep-clean");
                    Directory.CreateDirectory(untrustedUninst);
                    Directory.CreateDirectory(untrustedSweep);
                    Directory.CreateDirectory(staleSweepNested);
                    Directory.CreateDirectory(staleSweepClean);
                    string uuFile = Path.Combine(untrustedUninst, "keep.txt");
                    string usFile = Path.Combine(untrustedSweep, "keep.txt");
                    string nestedFile = Path.Combine(staleSweepNested, "keep_nested.txt");
                    string cleanTopFile = Path.Combine(staleSweepClean, "KeyKeyUninstSweep.exe");
                    File.WriteAllText(uuFile, "u", new UTF8Encoding(false));
                    File.WriteAllText(usFile, "s", new UTF8Encoding(false));
                    File.WriteAllText(nestedFile, "n", new UTF8Encoding(false));
                    File.WriteAllText(cleanTopFile, "c", new UTF8Encoding(false));
                    DateTime oldUtc = DateTime.UtcNow.AddMinutes(-20);
                    foreach (string d in new[] { untrustedUninst, untrustedSweep, staleSweepNonRec, staleSweepClean })
                    {
                        Directory.SetLastWriteTimeUtc(d, oldUtc);
                    }
                    TsfHotSwapInterop.SweepStaleUninstStagingAndSweeperFiles("", sweepTestRoot, true);
                    if (!File.Exists(uuFile) || !File.Exists(usFile) || !Directory.Exists(untrustedUninst) || !Directory.Exists(untrustedSweep))
                        throw new Exception("SweepStaleUninstStagingAndSweeperFiles(requireAdminAcl=true) deleted untrusted inherited-ACL staging/sweeper directories!");
                    long sweepCleanMs = RetryUntilCleared(
                        () =>
                        {
                            // Re-apply oldUtc before each retry because NTFS advances LastWriteTimeUtc when a
                            // STATUS_DELETE_PENDING file completes unlinking after Defender RTP closes its handle.
                            if (Directory.Exists(staleSweepClean))
                            {
                                try { Directory.SetLastWriteTimeUtc(staleSweepClean, oldUtc); } catch { }
                            }
                            TsfHotSwapInterop.SweepStaleUninstStagingAndSweeperFiles("", sweepTestRoot, false);
                        },
                        () => Directory.Exists(staleSweepClean),
                        10000,
                        100);
                    if (sweepCleanMs < 0)
                        throw new Exception("SweepStaleUninstStagingAndSweeperFiles(requireAdminAcl=false) failed to clean backdated flat KeyKeyWin-Sweep-clean directory within 10000ms (diag=" + FormatResidualDirectoryDiagnostics(staleSweepClean) + ").");
                    if (!File.Exists(nestedFile) || !Directory.Exists(staleSweepNested))
                        throw new Exception("SweepStaleUninstStagingAndSweeperFiles unexpectedly performed recursive deletion into nested subdirectory!");

                    string testedPriv = TsfHotSwapInterop.VerifyProcessPrivilegeEnableAndRestoreRoundTrip();
                    if (string.IsNullOrWhiteSpace(testedPriv))
                        throw new Exception("VerifyProcessPrivilegeEnableAndRestoreRoundTrip returned an empty privilege name.");

                    string ownerDir = Path.Combine(Path.GetTempPath(), "kk_owner_test_" + Guid.NewGuid().ToString("N"));
                    try
                    {
                        Directory.CreateDirectory(ownerDir);
                        string ownerFile = Path.Combine(ownerDir, "probe.txt");
                        File.WriteAllText(ownerFile, "owner", new UTF8Encoding(false));
                        bool preRestorePriv = TsfHotSwapInterop.IsCurrentProcessPrivilegeEnabled("SeRestorePrivilege");
                        bool preTakeOwnPriv = TsfHotSwapInterop.IsCurrentProcessPrivilegeEnabled("SeTakeOwnershipPrivilege");
                        TsfHotSwapInterop.TryTransferTreeOwnerToSid(ownerDir, curUserSid);
                        if (isElevSelfTest)
                        {
                            TsfHotSwapInterop.TryTransferTreeOwnerToSid(ownerDir, adminsSidCheck);
                            IdentityReference gotAdmin = File.GetAccessControl(ownerFile, AccessControlSections.Owner).GetOwner(typeof(SecurityIdentifier));
                            if (gotAdmin == null || !gotAdmin.Equals(adminsSidCheck))
                                throw new Exception("TryTransferTreeOwnerToSid failed to assign BuiltinAdministratorsSid owner on elevated run.");
                            TsfHotSwapInterop.TryTransferTreeOwnerToSid(ownerDir, curUserSid);
                            IdentityReference gotUser = File.GetAccessControl(ownerFile, AccessControlSections.Owner).GetOwner(typeof(SecurityIdentifier));
                            if (gotUser == null || !gotUser.Equals(curUserSid))
                                throw new Exception("TryTransferTreeOwnerToSid failed to restore current user owner via SeRestorePrivilege.");
                        }
                        if (TsfHotSwapInterop.IsCurrentProcessPrivilegeEnabled("SeRestorePrivilege") != preRestorePriv ||
                            TsfHotSwapInterop.IsCurrentProcessPrivilegeEnabled("SeTakeOwnershipPrivilege") != preTakeOwnPriv)
                        {
                            throw new Exception("TryTransferTreeOwnerToSid leaked enabled SeRestorePrivilege/SeTakeOwnershipPrivilege on process token!");
                        }
                    }
                    finally
                    {
                        try { if (Directory.Exists(ownerDir)) Directory.Delete(ownerDir, true); } catch { }
                    }

                    // 8b. Verify v1.0.35 consecutive 64-bit -> 32-bit regsvr32 exit-5 idempotency predicate
                    if (!TsfHotSwapInterop.ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(5, false, false, false) ||
                        TsfHotSwapInterop.ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(5, true, false, false) ||
                        TsfHotSwapInterop.ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(5, false, true, false) ||
                        TsfHotSwapInterop.ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(5, false, false, true) ||
                        TsfHotSwapInterop.ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(3, false, false, false))
                    {
                        throw new Exception("ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered failed strict residual-key guard assertions.");
                    }

                    // 8. Verify PE header checksums on KeyKeyPhraseHelper.dll, KeyKeyUninstall.exe, and present sibling shipping binaries
                    uint hSum, cSum;
                    if (!TsfHotSwapInterop.VerifyPeHeaderCheckSum(helperDllPath, out hSum, out cSum))
                        throw new Exception("PE checksum invalid for KeyKeyPhraseHelper.dll: header=0x" + hSum.ToString("X8") + " computed=0x" + cSum.ToString("X8"));
                    string selfLocation = Assembly.GetExecutingAssembly().Location;
                    uint uSum, ucSum;
                    if (!TsfHotSwapInterop.VerifyPeHeaderCheckSum(selfLocation, out uSum, out ucSum))
                        throw new Exception("PE checksum invalid for KeyKeyUninstall.exe: header=0x" + uSum.ToString("X8") + " computed=0x" + ucSum.ToString("X8"));
                    string[] siblingBinaries = new[]
                    {
                        "KeyKeyTSF64.dll",
                        "KeyKeyTSF_arm64.dll",
                        "KeyKeyTSF_x64.dll",
                        "KeyKeyTSF32.dll",
                        "KeyKeyUIHost.exe",
                        "KeyKeyPreferences.exe"
                    };
                    foreach (string sibName in siblingBinaries)
                    {
                        string sibPath = Path.Combine(selfDir, sibName);
                        if (!File.Exists(sibPath)) continue;
                        uint sHdr, sComp;
                        if (!TsfHotSwapInterop.VerifyPeHeaderCheckSum(sibPath, out sHdr, out sComp))
                            throw new Exception("PE checksum invalid for " + sibName + ": header=0x" + sHdr.ToString("X8") + " computed=0x" + sComp.ToString("X8"));
                    }
                }
                finally
                {
                    for (int i = 0; i < tempSweeperDirsToClean.Count; ++i)
                    {
                        try { if (Directory.Exists(tempSweeperDirsToClean[i])) DeleteDirectoryWithRetry(tempSweeperDirsToClean[i], 3000, 100); } catch { }
                    }
                }

                DeleteDirectoryWithRetry(isolatedDir, 10000, 100);
                Console.WriteLine("KeyKeyUninstall self-test PASSED (3 locales x 6 DPI scales zero-clip layout, preserve-user-data default, CLI arg builder, targetAppData locale, Win32 QuoteArg, ACL-isolated --cleanup-worker self-cleanup, untrusted stage/sweep rejection, SeRestorePrivilege owner transfer, pinned quarantine dir TOCTOU guard, MoveFileExW IntPtr.Zero contract, live mapped DLL + running EXE immediate quarantine removal, bounded sweep/delete retry + Win32 lock diagnostics, native .NET/Win32 per-file Medium-IL reset, .cin symmetry, Explorer FileExts & cross-SID User Profile cleanup, valid PE header checksums).");
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("KeyKeyUninstall self-test FAILED: " + ex);
                return 1;
            }
        }

        private static class SelfTestNative
        {
            [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
            internal static extern IntPtr CreateFileW(
                string lpFileName, uint dwDesiredAccess, uint dwShareMode, IntPtr lpSecurityAttributes,
                uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);

            [DllImport("kernel32.dll", SetLastError = true)]
            internal static extern bool CloseHandle(IntPtr hObject);

            internal const int ProcessMachineTypeInfo = 9;
            internal const ushort ImageFileMachineI386 = 0x014C;
            internal const ushort ImageFileMachineAmd64 = 0x8664;
            internal const ushort ImageFileMachineArm64 = 0xAA64;
            internal const ushort ProcessorArchitectureAmd64 = 9;
            internal const ushort ProcessorArchitectureArm64 = 12;

            [StructLayout(LayoutKind.Sequential)]
            internal struct PROCESS_MACHINE_INFORMATION
            {
                public ushort ProcessMachine;
                public ushort Res0;
                public uint MachineAttributes;
            }

            [StructLayout(LayoutKind.Sequential)]
            internal struct SYSTEM_INFO
            {
                public ushort wProcessorArchitecture;
                public ushort wReserved;
                public uint dwPageSize;
                public IntPtr lpMinimumApplicationAddress;
                public IntPtr lpMaximumApplicationAddress;
                public UIntPtr dwActiveProcessorMask;
                public uint dwNumberOfProcessors;
                public uint dwProcessorType;
                public uint dwAllocationGranularity;
                public ushort wProcessorLevel;
                public ushort wProcessorRevision;
            }

            [DllImport("kernel32.dll", ExactSpelling = true)]
            private static extern IntPtr GetCurrentProcess();

            [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
            private static extern bool GetProcessInformation(
                IntPtr hProcess,
                int ProcessInformationClass,
                out PROCESS_MACHINE_INFORMATION ProcessInformation,
                uint ProcessInformationSize);

            [DllImport("kernel32.dll", ExactSpelling = true)]
            private static extern void GetSystemInfo(out SYSTEM_INFO lpSystemInfo);

            internal static bool IsNativeArm64ProcessMachine(
                bool hasProcMachineInfo, ushort procMachine, ushort sysInfoProcessorArch)
            {
                return hasProcMachineInfo
                    ? (procMachine == ImageFileMachineArm64)
                    : (sysInfoProcessorArch == ProcessorArchitectureArm64);
            }

            internal static bool IsCurrentProcessNativeArm64()
            {
                bool hasProcMachineInfo = false;
                ushort procMachine = 0;
                try
                {
                    PROCESS_MACHINE_INFORMATION machineInfo;
                    if (GetProcessInformation(
                            GetCurrentProcess(),
                            ProcessMachineTypeInfo,
                            out machineInfo,
                            (uint)Marshal.SizeOf(typeof(PROCESS_MACHINE_INFORMATION))) &&
                        machineInfo.ProcessMachine != 0)
                    {
                        hasProcMachineInfo = true;
                        procMachine = machineInfo.ProcessMachine;
                    }
                }
                catch (EntryPointNotFoundException)
                {
                }

                SYSTEM_INFO sysInfo;
                GetSystemInfo(out sysInfo);
                return IsNativeArm64ProcessMachine(hasProcMachineInfo, procMachine, sysInfo.wProcessorArchitecture);
            }

            internal static string SelectLockTestDllPath(string selfDir, string helperDllPath, bool isNativeArm64Process)
            {
                if (!isNativeArm64Process)
                {
                    return helperDllPath;
                }
                if (!string.IsNullOrWhiteSpace(selfDir))
                {
                    string arm64Sibling = Path.Combine(selfDir, "KeyKeyTSF_arm64.dll");
                    if (File.Exists(arm64Sibling))
                    {
                        return arm64Sibling;
                    }
                }
                return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "version.dll");
            }

            [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
            internal static extern IntPtr LoadLibraryW(string lpLibFileName);

            [DllImport("kernel32.dll", SetLastError = true)]
            internal static extern bool FreeLibrary(IntPtr hLibModule);

            [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
            internal static extern IntPtr GetModuleHandleW(string lpModuleName);

            [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
            internal static extern bool DeleteFileW(string lpFileName);

            [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
            internal static extern bool RemoveDirectoryW(string lpPathName);

            [DllImport("kernel32.dll", SetLastError = true)]
            private static extern bool DeviceIoControl(
                IntPtr hDevice, uint dwIoControlCode, byte[] lpInBuffer, int nInBufferSize,
                IntPtr lpOutBuffer, int nOutBufferSize, out int lpBytesReturned, IntPtr lpOverlapped);

            internal static void CreateJunction(string junctionPath, string targetDir)
            {
                string printName = Path.GetFullPath(targetDir).TrimEnd('\\');
                if (printName.Length == 2 && printName[1] == ':') printName += "\\";
                string subName = @"\??\" + printName;
                byte[] subBytes = Encoding.Unicode.GetBytes(subName);
                byte[] printBytes = Encoding.Unicode.GetBytes(printName);
                int totalLen = 16 + subBytes.Length + 2 + printBytes.Length + 2;
                byte[] buf = new byte[totalLen];
                Array.Copy(BitConverter.GetBytes(0xA0000003u), 0, buf, 0, 4);
                Array.Copy(BitConverter.GetBytes((ushort)(totalLen - 8)), 0, buf, 4, 2);
                Array.Copy(BitConverter.GetBytes((ushort)0), 0, buf, 8, 2);
                Array.Copy(BitConverter.GetBytes((ushort)subBytes.Length), 0, buf, 10, 2);
                Array.Copy(BitConverter.GetBytes((ushort)(subBytes.Length + 2)), 0, buf, 12, 2);
                Array.Copy(BitConverter.GetBytes((ushort)printBytes.Length), 0, buf, 14, 2);
                Array.Copy(subBytes, 0, buf, 16, subBytes.Length);
                Array.Copy(printBytes, 0, buf, 16 + subBytes.Length + 2, printBytes.Length);

                Directory.CreateDirectory(junctionPath);
                IntPtr hDir = CreateFileW(junctionPath, 0x40000000u, 0u, IntPtr.Zero, 3u, 0x02200000u, IntPtr.Zero);
                if (hDir == IntPtr.Zero || hDir == new IntPtr(-1))
                {
                    throw new IOException("CreateFileW failed for junction '" + junctionPath + "' (Win32 " + Marshal.GetLastWin32Error() + ")");
                }
                try
                {
                    int returned;
                    if (!DeviceIoControl(hDir, 0x000900A4u, buf, buf.Length, IntPtr.Zero, 0, out returned, IntPtr.Zero))
                    {
                        throw new IOException("FSCTL_SET_REPARSE_POINT failed for junction '" + junctionPath + "' (Win32 " + Marshal.GetLastWin32Error() + ")");
                    }
                }
                finally
                {
                    CloseHandle(hDir);
                }
            }
        }

        private sealed class UninstallDialog : SimulatedTestAwareForm
        {
            private readonly CheckBox _chkPreserve;
            private readonly TableLayoutPanel _root;
            private readonly WinFormsDpiHelper.DpiFontBag _fonts = new WinFormsDpiHelper.DpiFontBag();
            private readonly bool _isSimulatedTest;
            private float _scale;
            private Icon _appIcon;

            public bool RemoveUserData { get { return !_chkPreserve.Checked; } }

            public UninstallDialog(string lang, string installDir, bool initialRemoveUserData, float? testDpiScale = null)
                : base(testDpiScale.HasValue)
            {
                _isSimulatedTest = testDpiScale.HasValue;
                Text = T(lang, "解除安裝 KeyKey for Windows 11", "卸载 KeyKey for Windows 11", "Uninstall KeyKey for Windows 11");
                AutoScaleMode = AutoScaleMode.None;
                _scale = WinFormsDpiHelper.GetDpiScale(this, testDpiScale);
                Font = _fonts.Create("Microsoft JhengHei UI", 9.5f, _scale, FontStyle.Regular);
                FormBorderStyle = FormBorderStyle.FixedDialog;
                MaximizeBox = false;
                MinimizeBox = false;
                StartPosition = FormStartPosition.CenterScreen;
                BackColor = Color.FromArgb(248, 250, 252);

                _appIcon = WinFormsDpiHelper.LoadAppIcon(typeof(WinFormsDpiHelper).Assembly);
                if (_appIcon != null) Icon = _appIcon;

                int clientW = WinFormsDpiHelper.ClampClientSizeToWorkingArea(
                    this, WinFormsDpiHelper.ScaleSize(580, 280, _scale), _scale, _isSimulatedTest).Width;
                int pad = WinFormsDpiHelper.Scale(18, _scale);

                _root = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4, Padding = new Padding(pad) };
                _root.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                _root.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _root.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _root.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
                _root.RowStyles.Add(new RowStyle(SizeType.AutoSize));

                _root.Controls.Add(new Label
                {
                    Text = T(lang, "確定要解除安裝 KeyKey for Windows 11？", "确定要卸载 KeyKey for Windows 11？", "Are you sure you want to uninstall KeyKey for Windows 11?"),
                    Font = _fonts.Create("Microsoft JhengHei UI", 11.5f, _scale, FontStyle.Bold),
                    ForeColor = Color.FromArgb(30, 41, 59),
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    Margin = WinFormsDpiHelper.ScalePadding(0, 0, 0, 8, _scale)
                }, 0, 0);

                _root.Controls.Add(new Label
                {
                    Text = T(lang, "安裝路徑：", "安装路径：", "Install folder: ") + installDir + "\n" +
                           T(lang, "這將移除輸入法服務、系統檔案與 .cin 雙擊關聯。", "这将移除输入法服务、系统文件与 .cin 双击关联。", "This removes the TSF input service, program files, and .cin file association."),
                    ForeColor = Color.FromArgb(71, 85, 105),
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    Margin = WinFormsDpiHelper.ScalePadding(0, 0, 0, 12, _scale)
                }, 0, 1);

                string chkText = T(
                    lang,
                    "保留我的個人詞庫、自訂 .cin 表格與偏好設定 (%APPDATA%\\KeyKey)",
                    "保留我的个人词库、自定义 .cin 码表与偏好设置 (%APPDATA%\\KeyKey)",
                    "Keep my personal user phrases, custom .cin tables, and preferences (%APPDATA%\\KeyKey)");
                int chkAvailW = Math.Max(120, clientW - pad * 2 - WinFormsDpiHelper.Scale(8, _scale));
                _chkPreserve = new CheckBox
                {
                    Text = chkText,
                    Checked = !initialRemoveUserData,
                    AutoSize = false,
                    Dock = DockStyle.Top,
                    CheckAlign = ContentAlignment.TopLeft,
                    TextAlign = ContentAlignment.TopLeft,
                    Height = WinFormsDpiHelper.MeasureWrappedCheckBoxHeight(chkText, Font, chkAvailW, _scale),
                    Margin = WinFormsDpiHelper.ScalePadding(0, 4, 0, 12, _scale)
                };
                _root.Controls.Add(_chkPreserve, 0, 2);

                var btnBar = new FlowLayoutPanel { Dock = DockStyle.Fill, FlowDirection = FlowDirection.RightToLeft, AutoSize = true, WrapContents = false };
                var btnCancel = new Button
                {
                    Text = T(lang, "取消", "取消", "Cancel"),
                    AutoSize = true,
                    MinimumSize = WinFormsDpiHelper.ScaleSize(96, 34, _scale),
                    Padding = WinFormsDpiHelper.ScalePadding(10, 2, 10, 2, _scale),
                    Margin = WinFormsDpiHelper.ScalePadding(6, 0, 0, 0, _scale),
                    DialogResult = DialogResult.Cancel
                };
                var btnUninstall = new Button
                {
                    Text = T(lang, "解除安裝", "卸载", "Uninstall"),
                    AutoSize = true,
                    MinimumSize = WinFormsDpiHelper.ScaleSize(112, 34, _scale),
                    Padding = WinFormsDpiHelper.ScalePadding(10, 2, 10, 2, _scale),
                    Margin = new Padding(0),
                    DialogResult = DialogResult.OK
                };
                btnBar.Controls.Add(btnCancel);
                btnBar.Controls.Add(btnUninstall);
                _root.Controls.Add(btnBar, 0, 3);

                AcceptButton = null;
                CancelButton = btnCancel;
                Controls.Add(_root);
                ActiveControl = btnCancel;

                RefitClientHeight(clientW, _isSimulatedTest);
            }

            private void RefitClientHeight(int targetClientW, bool bypassClamp)
            {
                int availW = Math.Max(120, targetClientW - _root.Padding.Horizontal - WinFormsDpiHelper.Scale(8, _scale));
                _chkPreserve.Height = WinFormsDpiHelper.MeasureWrappedCheckBoxHeight(_chkPreserve.Text, Font, availW, _scale);
                int prefH = _root.GetPreferredSize(new Size(targetClientW, 0)).Height;
                ClientSize = WinFormsDpiHelper.ClampClientSizeToWorkingArea(
                    this,
                    new Size(targetClientW, Math.Max(WinFormsDpiHelper.Scale(240, _scale), prefH + WinFormsDpiHelper.Scale(10, _scale))),
                    _scale,
                    bypassClamp);
            }

            protected override void OnDpiChanged(DpiChangedEventArgs e)
            {
                base.OnDpiChanged(e);
                if (_isSimulatedTest) return;
                WinFormsDpiHelper.HandleFormDpiChanged(this, e, ref _scale, _fonts, 0, 0, () =>
                {
                    RefitClientHeight(ClientSize.Width, false);
                });
            }

            internal void VerifyLayoutForTest(string lang)
            {
                try
                {
                    WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "UninstallDialog[" + lang + ",scale=" + _scale.ToString("0.00", CultureInfo.InvariantCulture) + "]",
                        _scale);
                }
                finally
                {
                    Hide();
                }
            }

            protected override void Dispose(bool disposing)
            {
                base.Dispose(disposing);
                if (disposing)
                {
                    if (_appIcon != null)
                    {
                        _appIcon.Dispose();
                        _appIcon = null;
                    }
                    _fonts.Dispose();
                }
            }
        }

        private sealed class ProgressDialog : SimulatedTestAwareForm
        {
            private readonly TableLayoutPanel _stack;
            private readonly WinFormsDpiHelper.DpiFontBag _fonts = new WinFormsDpiHelper.DpiFontBag();
            private readonly bool _isSimulatedTest;
            private float _scale;
            private Icon _appIcon;

            public ProgressDialog(string lang, float? testDpiScale = null)
                : base(testDpiScale.HasValue)
            {
                _isSimulatedTest = testDpiScale.HasValue;
                Text = T(lang, "正在解除安裝 KeyKey...", "正在卸载 KeyKey...", "Uninstalling KeyKey...");
                _appIcon = WinFormsDpiHelper.LoadAppIcon(typeof(WinFormsDpiHelper).Assembly);
                if (_appIcon != null)
                {
                    Icon = _appIcon;
                }
                AutoScaleMode = AutoScaleMode.None;
                _scale = WinFormsDpiHelper.GetDpiScale(this, testDpiScale);
                Font = _fonts.Create("Microsoft JhengHei UI", 9.5f, _scale, FontStyle.Regular);
                FormBorderStyle = FormBorderStyle.FixedDialog;
                ControlBox = false;
                StartPosition = FormStartPosition.CenterScreen;
                BackColor = Color.FromArgb(248, 250, 252);

                int clientW = WinFormsDpiHelper.ClampClientSizeToWorkingArea(
                    this, WinFormsDpiHelper.ScaleSize(460, 140, _scale), _scale, _isSimulatedTest).Width;

                _stack = new TableLayoutPanel
                {
                    Dock = DockStyle.Fill,
                    ColumnCount = 1,
                    RowCount = 2,
                    Padding = WinFormsDpiHelper.ScalePadding(18, _scale)
                };
                _stack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                _stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _stack.Controls.Add(new Label
                {
                    Text = T(lang, "正在移除輸入法服務與系統檔案，請稍候...", "正在移除输入法服务与系统文件，请稍候...", "Unregistering KeyKey TSF services and cleaning up files..."),
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    Margin = WinFormsDpiHelper.ScalePadding(0, 0, 0, 12, _scale)
                }, 0, 0);
                _stack.Controls.Add(new ProgressBar
                {
                    Dock = DockStyle.Top,
                    Style = ProgressBarStyle.Marquee,
                    Height = WinFormsDpiHelper.Scale(22, _scale)
                }, 0, 1);
                Controls.Add(_stack);

                RefitClientHeight(clientW, _isSimulatedTest);
            }

            private void RefitClientHeight(int targetClientW, bool bypassClamp)
            {
                int prefH = _stack.GetPreferredSize(new Size(targetClientW, 0)).Height;
                ClientSize = WinFormsDpiHelper.ClampClientSizeToWorkingArea(
                    this,
                    new Size(targetClientW, Math.Max(WinFormsDpiHelper.Scale(124, _scale), prefH + WinFormsDpiHelper.Scale(10, _scale))),
                    _scale,
                    bypassClamp);
            }

            protected override void OnDpiChanged(DpiChangedEventArgs e)
            {
                base.OnDpiChanged(e);
                if (_isSimulatedTest) return;
                WinFormsDpiHelper.HandleFormDpiChanged(this, e, ref _scale, _fonts, 0, 0, () =>
                {
                    RefitClientHeight(ClientSize.Width, false);
                });
            }

            internal void VerifyLayoutForTest(string lang)
            {
                try
                {
                    WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "ProgressDialog[" + lang + ",scale=" + _scale.ToString("0.00", CultureInfo.InvariantCulture) + "]",
                        _scale);
                }
                finally
                {
                    Hide();
                }
            }

            protected override void Dispose(bool disposing)
            {
                base.Dispose(disposing);
                if (disposing)
                {
                    if (_appIcon != null)
                    {
                        _appIcon.Dispose();
                        _appIcon = null;
                    }
                    _fonts.Dispose();
                }
            }
        }
    }
}
