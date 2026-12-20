//
// KeyKeyUninstall.cs
// Native Per-Monitor-DPI-V2 Windows 11 GUI Uninstaller for KeyKeyWin.
// Delegates canonical COM/TSF/ACL unregistration to Uninstall-KeyKeyWin.ps1 with CreateNoWindow=true
// (zero console windows), relocating via an Admin-ACL-restricted ProgramData staging directory so
// C:\Program Files\KeyKeyWin is never locked by the running uninstaller executable.
//

using System;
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
[assembly: AssemblyVersion("1.0.19.0")]
[assembly: AssemblyFileVersion("1.0.19.0")]
[assembly: AssemblyInformationalVersion("1.0.19-win11-2026")]

namespace KeyKeyInstaller
{
    internal static class KeyKeyUninstallProgram
    {
        private const string UninstallRegPath = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin";

        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            bool quiet = false;
            bool removeUserData = false;
            bool elevatedStage = false;
            bool elevatedRun = false;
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
                    installDir = args[++i];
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
                return RunElevatedStageAndRelocate(installDir, targetSid, targetAppData, removeUserData, quiet, lang);
            }
            if (elevatedRun)
            {
                return RunElevatedUninstallWorker(stageDir, installDir, targetSid, targetAppData, removeUserData, quiet, lang);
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
            // Uninstall-KeyKeyWin.ps1 quarantines our running KeyKeyUninstall.exe onto the same NTFS
            // volume so C:\Program Files\KeyKeyWin is deleted immediately before Process 1 even exits.
            string selfExe = Assembly.GetExecutingAssembly().Location;
            string workerArgs = BuildWorkerArgs("--elevated-stage", "", installDir, targetSid, targetAppData, removeUserData, quiet);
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
            string installDir, string targetSid, string targetAppData, bool removeUserData, bool quiet, string lang)
        {
            if (!IsAdministrator())
            {
                return 5;
            }

            string srcExe = Assembly.GetExecutingAssembly().Location;
            string srcDir = Path.GetDirectoryName(srcExe);
            string psScript = Path.Combine(srcDir, "Uninstall-KeyKeyWin.ps1");
            if (!File.Exists(psScript) && !string.IsNullOrEmpty(installDir))
            {
                psScript = Path.Combine(installDir, "Uninstall-KeyKeyWin.ps1");
            }
            if (!File.Exists(psScript))
            {
                if (!quiet)
                {
                    MessageBox.Show(
                        T(lang, "找不到 Uninstall-KeyKeyWin.ps1，無法繼續解除安裝。", "找不到 Uninstall-KeyKeyWin.ps1，无法继续卸载。", "Uninstall-KeyKeyWin.ps1 was not found."),
                        "KeyKey", MessageBoxButtons.OK, MessageBoxIcon.Error);
                }
                return 2;
            }

            // Create an Admin-only staging directory under ProgramData so non-admin processes cannot tamper.
            string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
            string stageDir = Path.Combine(progData, "KeyKeyWin-Uninst-" + Guid.NewGuid().ToString("N"));
            try
            {
                CreateAdminOnlyDirectory(stageDir);

                string stagedExe = Path.Combine(stageDir, "KeyKeyUninstall.exe");
                string stagedPs1 = Path.Combine(stageDir, "Uninstall-KeyKeyWin.ps1");
                File.Copy(srcExe, stagedExe, true);
                File.Copy(psScript, stagedPs1, true);

                string psDir = Path.GetDirectoryName(psScript) ?? srcDir;
                string srcInterop = Path.Combine(psDir, "TsfHotSwapInterop.cs");
                if (!File.Exists(srcInterop) && !string.IsNullOrEmpty(installDir))
                {
                    srcInterop = Path.Combine(installDir, "TsfHotSwapInterop.cs");
                }
                if (!File.Exists(srcInterop))
                {
                    string repoCand = Path.GetFullPath(Path.Combine(psDir, @"..\..\WindowsModern\Installer\TsfHotSwapInterop.cs"));
                    if (File.Exists(repoCand)) srcInterop = repoCand;
                }
                if (!File.Exists(srcInterop))
                {
                    throw new FileNotFoundException("TsfHotSwapInterop.cs was not found alongside Uninstall-KeyKeyWin.ps1.", srcInterop);
                }
                File.Copy(srcInterop, Path.Combine(stageDir, "TsfHotSwapInterop.cs"), true);

                string runArgs = BuildWorkerArgs("--elevated-run", stageDir, installDir, targetSid, targetAppData, removeUserData, quiet);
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
            string stageDir, string installDir, string targetSid, string targetAppData, bool removeUserData, bool quiet, string lang)
        {
            if (!IsAdministrator()) return 5;

            int exitCode = 1;
            string callerSelfExePath = null;
            string callerInstallDirPath = null;
            string callerSelfExeSha256 = null;
            string quarantineDirPath = null;
            try
            {
                string scriptPath = Path.Combine(stageDir, "Uninstall-KeyKeyWin.ps1");
                if (!File.Exists(scriptPath))
                {
                    exitCode = 2;
                    return exitCode;
                }

                if (!string.IsNullOrWhiteSpace(installDir))
                {
                    string candidateSelfExe = Path.Combine(installDir, "KeyKeyUninstall.exe");
                    if (File.Exists(candidateSelfExe))
                    {
                        string hashHex = ComputeFileSha256Hex(candidateSelfExe);
                        if (!string.IsNullOrEmpty(hashHex))
                        {
                            callerSelfExePath = candidateSelfExe;
                            callerInstallDirPath = installDir;
                            callerSelfExeSha256 = hashHex;
                        }
                    }
                }

                var psArgs = new StringBuilder();
                psArgs.Append("-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ");
                psArgs.Append(QuoteArg(scriptPath));
                psArgs.Append(" -NoElevate");
                if (!string.IsNullOrWhiteSpace(installDir))
                {
                    psArgs.Append(" -InstallDir ").Append(QuoteArg(installDir));
                }
                if (!string.IsNullOrWhiteSpace(targetSid))
                {
                    psArgs.Append(" -TargetUserSid ").Append(QuoteArg(targetSid));
                }
                if (!string.IsNullOrWhiteSpace(targetAppData))
                {
                    psArgs.Append(" -TargetUserAppData ").Append(QuoteArg(targetAppData));
                }
                if (removeUserData)
                {
                    psArgs.Append(" -RemoveUserData");
                }
                if (!string.IsNullOrEmpty(callerSelfExePath))
                {
                    psArgs.Append(" -QuietSelfExe ").Append(QuoteArg(callerSelfExePath));
                }

                string stdoutText = "";
                string errorText = "";

                if (quiet)
                {
                    exitCode = RunHiddenPowerShell(psArgs.ToString(), out stdoutText, out errorText);
                }
                else
                {
                    using (var prog = new ProgressDialog(lang))
                    {
                        prog.Shown += async (s, e) =>
                        {
                            string stdOut = "";
                            string errOut = "";
                            int rc = await Task.Run(() => RunHiddenPowerShell(psArgs.ToString(), out stdOut, out errOut));
                            exitCode = rc;
                            stdoutText = stdOut;
                            errorText = errOut;
                            prog.Close();
                        };
                        Application.Run(prog);
                    }
                }

                quarantineDirPath = ExtractQuarantineDirFromOutput(stdoutText);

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
                        string cleanErr = FormatCleanPowerShellError(errorText);
                        string failMsg = T(lang, "解除安裝過程中發生錯誤：", "卸载过程中发生错误：", "An error occurred during uninstallation:") + "\n\n" + cleanErr;
                        MessageBox.Show(failMsg, T(lang, "解除安裝失敗", "卸载失败", "Uninstall Failed"), MessageBoxButtons.OK, MessageBoxIcon.Error);
                    }
                }

                return exitCode;
            }
            finally
            {
                ScheduleSelfCleanup(
                    stageDir,
                    (exitCode == 0) ? callerSelfExePath : null,
                    (exitCode == 0) ? callerInstallDirPath : null,
                    (exitCode == 0) ? callerSelfExeSha256 : null,
                    (exitCode == 0) ? quarantineDirPath : null);
            }
        }

        private static string ExtractQuarantineDirFromOutput(string stdoutText)
        {
            if (string.IsNullOrWhiteSpace(stdoutText)) return null;
            const string marker = "[KEYKEY_QUARANTINE_DIR]";
            string[] lines = stdoutText.Replace("\r\n", "\n").Split('\n');
            for (int i = lines.Length - 1; i >= 0; --i)
            {
                string trimmed = lines[i].Trim();
                if (trimmed.StartsWith(marker, StringComparison.Ordinal))
                {
                    string candidate = trimmed.Substring(marker.Length).Trim();
                    if (!string.IsNullOrEmpty(candidate)) return candidate;
                }
            }
            return null;
        }

        internal static string FormatCleanPowerShellError(string raw)
        {
            if (string.IsNullOrWhiteSpace(raw)) return "";
            var kept = new System.Collections.Generic.List<string>();
            string[] lines = raw.Replace("\r\n", "\n").Split('\n');
            foreach (string line in lines)
            {
                string t = line.Trim();
                if (t.Length == 0) continue;
                if ((t.StartsWith("At ", StringComparison.Ordinal) && t.IndexOf(" char:", StringComparison.Ordinal) > 0) ||
                    (t.StartsWith("位於 ", StringComparison.Ordinal) && t.IndexOf(" 字元:", StringComparison.Ordinal) > 0) ||
                    (t.StartsWith("所在位置 ", StringComparison.Ordinal) && t.IndexOf(" 字符:", StringComparison.Ordinal) > 0) ||
                    System.Text.RegularExpressions.Regex.IsMatch(t, @"\.ps1:\d+", System.Text.RegularExpressions.RegexOptions.IgnoreCase))
                    break;
                if (t.StartsWith("+ ", StringComparison.Ordinal) ||
                    t.StartsWith("+~", StringComparison.Ordinal))
                    break;
                if (t.Replace("~", "").Replace("+", "").Trim().Length == 0)
                    continue;
                kept.Add(t);
            }
            string cleaned = string.Join(Environment.NewLine, kept).Trim();
            return string.IsNullOrEmpty(cleaned) ? raw.Trim() : cleaned;
        }

        private static int RunHiddenPowerShell(string arguments, out string stderrOut)
        {
            string ignoredStdout;
            return RunHiddenPowerShell(arguments, out ignoredStdout, out stderrOut);
        }

        private static int RunHiddenPowerShell(string arguments, out string stdoutOut, out string stderrOut)
        {
            stdoutOut = "";
            stderrOut = "";
            string psExe = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), @"WindowsPowerShell\v1.0\powershell.exe");
            if (!File.Exists(psExe)) psExe = "powershell.exe";
            var psi = new ProcessStartInfo
            {
                FileName = psExe,
                Arguments = arguments,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System)
            };
            // Never propagate a corrupted %LIB% (e.g. unexpanded literal '%LIB%') into child PowerShell Add-Type/csc.exe (CS1668).
            psi.EnvironmentVariables.Remove("LIB");
            using (Process p = Process.Start(psi))
            {
                if (p == null) return 1;
                Task<string> stderrTask = p.StandardError.ReadToEndAsync();
                string stdout = p.StandardOutput.ReadToEnd();
                p.WaitForExit();
                string stderr = stderrTask.GetAwaiter().GetResult();
                stdoutOut = (stdout ?? "").Trim();
                stderrOut = !string.IsNullOrWhiteSpace(stderr) ? stderr.Trim() : stdoutOut;
                return p.ExitCode;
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

        private static void ScheduleSelfCleanup(
            string stageDir, string quietSelfExe = null, string quietInstallDir = null, string quietSelfSha256 = null, string quarantineDir = null, bool requireQuarantineAdminAcl = true)
        {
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
                    return;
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

                // Launch powershell.exe directly (no cmd.exe / no AutoRun) using 100% pure .NET BCL calls
                // and an empty PSModulePath so Windows PowerShell 5.1 never stalls on first-use module discovery
                // across preinstalled runner modules; pass all paths via EnvironmentVariables so '&' works natively,
                // quiet/caller EXE deletion remains bound to this uninstall's SHA-256 and Uninstall registry guard,
                // and quarantine deletion enforces owner/protected-DACL + creation-time identity on every tick.
                string psScript =
                    "function Test-KkQDir([string]$p,[long]$tk,[bool]$adm){" +
                    "  try{" +
                    "    if((-not $p) -or (-not [IO.Directory]::Exists($p))){return $false}" +
                    "    $da=[IO.FileAttributes]::Directory -bor [IO.FileAttributes]::ReparsePoint;" +
                    "    if(([IO.File]::GetAttributes($p) -band $da) -ne [IO.FileAttributes]::Directory){return $false}" +
                    "    if(($tk -le 0) -or ([IO.Directory]::GetCreationTimeUtc($p).Ticks -ne $tk)){return $false}" +
                    "    if($adm){" +
                    "      $ba=New-Object Security.Principal.SecurityIdentifier([Security.Principal.WellKnownSidType]::BuiltinAdministratorsSid,$null);" +
                    "      $sy=New-Object Security.Principal.SecurityIdentifier([Security.Principal.WellKnownSidType]::LocalSystemSid,$null);" +
                    "      $sec=[IO.Directory]::GetAccessControl($p,[Security.AccessControl.AccessControlSections]::Owner -bor [Security.AccessControl.AccessControlSections]::Access);" +
                    "      $ow=$sec.GetOwner([Security.Principal.SecurityIdentifier]);" +
                    "      if(($null -eq $ow) -or ((-not $ow.Equals($ba)) -and (-not $ow.Equals($sy)))){return $false}" +
                    "      if(-not $sec.AreAccessRulesProtected){return $false}" +
                    "      $ha=$false; $hs=$false;" +
                    "      foreach($rr in $sec.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){" +
                    "        $r=$rr -as [Security.AccessControl.FileSystemAccessRule];" +
                    "        $sid=if($null -ne $rr){$rr.IdentityReference -as [Security.Principal.SecurityIdentifier]}else{$null};" +
                    "        if(($null -eq $r) -or ($null -eq $sid) -or ($r.AccessControlType -ne [Security.AccessControl.AccessControlType]::Allow) -or ((-not $sid.Equals($ba)) -and (-not $sid.Equals($sy)))){return $false}" +
                    "        if((($r.PropagationFlags -band [Security.AccessControl.PropagationFlags]::InheritOnly) -eq 0) -and (($r.FileSystemRights -band [Security.AccessControl.FileSystemRights]::FullControl) -eq [Security.AccessControl.FileSystemRights]::FullControl)){" +
                    "          if($sid.Equals($ba)){$ha=$true}" +
                    "          if($sid.Equals($sy)){$hs=$true}" +
                    "        }" +
                    "      }" +
                    "      if((-not $ha) -or (-not $hs)){return $false}" +
                    "      if(([IO.File]::GetAttributes($p) -band [IO.FileAttributes]::ReparsePoint) -ne 0){return $false}" +
                    "    }" +
                    "    return $true" +
                    "  }catch{return $false}" +
                    "}" +
                    "$s=$env:KK_CLEANUP_STAGE; $qe=$env:KK_CLEANUP_QUIET_EXE; $qd=$env:KK_CLEANUP_QUIET_DIR; $qh=$env:KK_CLEANUP_QUIET_SHA256; $qr=$env:KK_CLEANUP_QUARANTINE_DIR; $qp=$env:KK_CLEANUP_QPARENT_DIR; $qAdm=($env:KK_CLEANUP_REQUIRE_QADMIN -eq '1'); $qrTk=[long]0; if($env:KK_CLEANUP_QUARANTINE_TICKS){[void][long]::TryParse($env:KK_CLEANUP_QUARANTINE_TICKS,[ref]$qrTk)}; $qpTk=[long]0; if($env:KK_CLEANUP_QPARENT_TICKS){[void][long]::TryParse($env:KK_CLEANUP_QPARENT_TICKS,[ref]$qpTk)}; $qdAllowed=[bool]($qd -and $qe -and $qh);" +
                    "for($i=0;$i -lt 40;$i++){" +
                    "  [Threading.Thread]::Sleep(250);" +
                    "  $reinstalled=$false;" +
                    "  if($qd){" +
                    "    try{" +
                    "      $rk=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64);" +
                    "      try{" +
                    "        $uk=$rk.OpenSubKey('Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\KeyKeyWin');" +
                    "        if($uk){try{$loc=$uk.GetValue('InstallLocation'); if($loc -and [string]::Equals(([string]$loc).TrimEnd('\\','/'),$qd.TrimEnd('\\','/'),[StringComparison]::OrdinalIgnoreCase)){$reinstalled=$true}}finally{$uk.Dispose()}}" +
                    "      }finally{$rk.Dispose()}" +
                    "    }catch{}" +
                    "  }" +
                    "  if($qe -and $qh -and [IO.File]::Exists($qe)){" +
                    "    if($reinstalled){$qe='';$qdAllowed=$false}" +
                    "    else{" +
                    "      try{" +
                    "        $sha=[Security.Cryptography.SHA256]::Create();" +
                    "        try{" +
                    "          $fs=[IO.File]::Open($qe,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete);" +
                    "          try{$cur=[BitConverter]::ToString($sha.ComputeHash($fs)).Replace('-','')}finally{$fs.Dispose()}" +
                    "        }finally{$sha.Dispose()}" +
                    "        if([string]::Equals($cur,$qh,[StringComparison]::OrdinalIgnoreCase)){" +
                    "          try{[IO.File]::SetAttributes($qe,[IO.FileAttributes]::Normal)}catch{}" +
                    "          [IO.File]::Delete($qe)" +
                    "        }else{$qe='';$qdAllowed=$false}" +
                    "      }catch{}" +
                    "    }" +
                    "  }" +
                    "  if($qdAllowed -and $qd -and (-not ($qe -and [IO.File]::Exists($qe))) -and [IO.Directory]::Exists($qd)){" +
                    "    if($reinstalled){$qdAllowed=$false}" +
                    "    else{try{[IO.Directory]::Delete($qd,$false)}catch{}}" +
                    "  }" +
                    "  if($qr -and [IO.Directory]::Exists($qr)){" +
                    "    try{" +
                    "      if(-not (Test-KkQDir $qr $qrTk $qAdm)){$qr='';$qp=''}" +
                    "      else{" +
                    "        foreach($f in [IO.Directory]::GetFiles($qr,'*',[IO.SearchOption]::TopDirectoryOnly)){if((([IO.File]::GetAttributes($f) -band [IO.FileAttributes]::ReparsePoint) -eq 0)){try{[IO.File]::SetAttributes($f,[IO.FileAttributes]::Normal)}catch{}; try{[IO.File]::Delete($f)}catch{}}}" +
                    "        if((([IO.File]::GetAttributes($qr) -band [IO.FileAttributes]::ReparsePoint) -eq 0) -and ([IO.Directory]::GetFileSystemEntries($qr).Length -eq 0)){[IO.Directory]::Delete($qr,$false)}" +
                    "        if(-not [IO.Directory]::Exists($qr)){$qr=''}" +
                    "      }" +
                    "    }catch{}" +
                    "  }" +
                    "  $qpDone=$true;" +
                    "  if($qp){" +
                    "    if($qr -and [IO.Directory]::Exists($qr)){$qpDone=$false}" +
                    "    elseif(-not [IO.Directory]::Exists($qp)){$qp='';$qpDone=$true}" +
                    "    else{" +
                    "      try{" +
                    "        if(-not (Test-KkQDir $qp $qpTk $qAdm)){$qp='';$qpDone=$true}" +
                    "        elseif([IO.Directory]::GetFileSystemEntries($qp).Length -gt 0){$qp='';$qpDone=$true}" +
                    "        else{try{[IO.Directory]::Delete($qp,$false)}catch{}; $qpDone=(-not [IO.Directory]::Exists($qp)); if($qpDone){$qp=''}}" +
                    "      }catch{$qpDone=(-not [IO.Directory]::Exists($qp))}" +
                    "    }" +
                    "  }" +
                    "  if($s -and [IO.Directory]::Exists($s)){" +
                    "    try{" +
                    "      foreach($f in [IO.Directory]::GetFiles($s,'*',[IO.SearchOption]::AllDirectories)){try{[IO.File]::SetAttributes($f,[IO.FileAttributes]::Normal)}catch{}}" +
                    "      [IO.Directory]::Delete($s,$true)" +
                    "    }catch{}" +
                    "  }" +
                    "  $sDone=(-not $s) -or (-not [IO.Directory]::Exists($s));" +
                    "  $qDone=(-not $qe) -or (-not [IO.File]::Exists($qe));" +
                    "  $qdDone=(-not $qdAllowed) -or (-not [IO.Directory]::Exists($qd));" +
                    "  $qrDone=((-not $qr) -or (-not [IO.Directory]::Exists($qr))) -and $qpDone;" +
                    "  if($sDone -and $qDone -and $qdDone -and $qrDone){break}" +
                    "}";
                string encoded = Convert.ToBase64String(Encoding.Unicode.GetBytes(psScript));
                string psExe = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), @"WindowsPowerShell\v1.0\powershell.exe");
                if (!File.Exists(psExe)) psExe = "powershell.exe";
                var psi = new ProcessStartInfo
                {
                    FileName = psExe,
                    Arguments = "-NoProfile -NonInteractive -EncodedCommand " + encoded,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System)
                };
                psi.EnvironmentVariables["PSModulePath"] = "";
                psi.EnvironmentVariables["KK_CLEANUP_STAGE"] = fullStage;
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_EXE"] = fullQuietExe ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_DIR"] = fullQuietDir ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUIET_SHA256"] = validSha256 ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUARANTINE_DIR"] = fullQuarantineDir ?? "";
                psi.EnvironmentVariables["KK_CLEANUP_QUARANTINE_TICKS"] = qrTicksStr;
                psi.EnvironmentVariables["KK_CLEANUP_QPARENT_DIR"] = qpDir;
                psi.EnvironmentVariables["KK_CLEANUP_QPARENT_TICKS"] = qpTicksStr;
                psi.EnvironmentVariables["KK_CLEANUP_REQUIRE_QADMIN"] = requireQuarantineAdminAcl ? "1" : "0";
                using (Process p = Process.Start(psi))
                {
                }
            }
            catch
            {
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

        private static int RunSelfTest(string isolatedDir)
        {
            try
            {
                if (Directory.Exists(isolatedDir)) Directory.Delete(isolatedDir, true);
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
                // PowerShell error sanitization, and SHA-256 identity binding.
                string dummyS, dummyE, dummyD, dummyH, dummyQ;
                if (ValidateSelfCleanupPaths(Path.Combine(isolatedDir, "NotAStageDir"), null, null, null, out dummyS, out dummyE, out dummyD, out dummyH, null, out dummyQ))
                    throw new Exception("ValidateSelfCleanupPaths accepted non-KeyKeyWin-Uninst- stage directory.");
                if (!ValidateSelfCleanupPaths(
                        Path.Combine(isolatedDir, "KeyKeyWin-Uninst-valid"), null, null, null,
                        out dummyS, out dummyE, out dummyD, out dummyH,
                        Path.Combine(isolatedDir, "NotQuarantine"), out dummyQ) || dummyQ != null)
                    throw new Exception("ValidateSelfCleanupPaths accepted non-KeyKeyWin-PendingDelete- quarantine directory.");

                string sampleRawPsErr =
                    "[Uninstall-KeyKeyWin] Sample error detail.\r\n" +
                    "At C:\\ProgramData\\KeyKeyWin-Uninst-abc\\Uninstall-KeyKeyWin.ps1:1068 char:17\r\n" +
                    "+                 throw \"[Uninstall-KeyKeyWin] Sample error detail.\"\r\n" +
                    "+                 ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\r\n" +
                    "    + CategoryInfo          : OperationStopped: (Sample:String) [], RuntimeException\r\n" +
                    "    + FullyQualifiedErrorId : Sample";
                string sanitizedErr = FormatCleanPowerShellError(sampleRawPsErr);
                if (sanitizedErr != "[Uninstall-KeyKeyWin] Sample error detail.")
                    throw new Exception("FormatCleanPowerShellError did not strip PowerShell stack trace cleanly: " + sanitizedErr);

                string sampleZhRawPsErr =
                    "[Uninstall-KeyKeyWin] 中文錯誤訊息。\r\n" +
                    "位於 C:\\ProgramData\\KeyKeyWin-Uninst-abc\\Uninstall-KeyKeyWin.ps1:1068 字元:17\r\n" +
                    "+                 throw \"[Uninstall-KeyKeyWin] 中文錯誤訊息。\"\r\n" +
                    "+                 ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\r\n" +
                    "    + CategoryInfo          : OperationStopped: (Sample:String) [], RuntimeException";
                string sanitizedZhErr = FormatCleanPowerShellError(sampleZhRawPsErr);
                if (sanitizedZhErr != "[Uninstall-KeyKeyWin] 中文錯誤訊息。")
                    throw new Exception("FormatCleanPowerShellError did not strip localized zh-TW PowerShell stack trace cleanly: " + sanitizedZhErr);

                bool isElevSelfTest = IsAdministrator();
                string testStageDir = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-selftest");
                string testQuietInstall = Path.Combine(isolatedDir, "Quiet & Install Sim");
                string testQuietExe = Path.Combine(testQuietInstall, "KeyKeyUninstall.exe");
                string testQuarantineOuter = Path.Combine(isolatedDir, "KeyKeyWin-PendingDelete");
                string testQuarantineDir = Path.Combine(testQuarantineOuter, "KeyKeyWin-PendingDelete-selftest");
                Directory.CreateDirectory(testStageDir);
                Directory.CreateDirectory(testQuietInstall);
                if (isElevSelfTest)
                {
                    TsfHotSwapInterop.EnsureTrustedDedicatedQuarantineContainer(testQuarantineOuter);
                    TsfHotSwapInterop.CreateAdminOnlyDirectory(testQuarantineDir);
                }
                else
                {
                    Directory.CreateDirectory(testQuarantineDir);
                }
                File.WriteAllText(Path.Combine(testStageDir, "dummy.txt"), "stage", new UTF8Encoding(false));
                File.WriteAllText(testQuietExe, "exe-v1", new UTF8Encoding(false));
                File.WriteAllText(Path.Combine(testQuarantineDir, "locked-0-KeyKeyUninstall.exe.pending"), "pending", new UTF8Encoding(false));
                string exeHash = ComputeFileSha256Hex(testQuietExe);
                if (string.IsNullOrEmpty(exeHash))
                    throw new Exception("ComputeFileSha256Hex returned empty for testQuietExe.");
                // Hold a directory handle without FILE_SHARE_DELETE on testQuarantineOuter until testQuarantineDir
                // is removed, deterministically proving ScheduleSelfCleanup retries empty outer-container removal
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
                try
                {
                    ScheduleSelfCleanup(testStageDir, testQuietExe, testQuietInstall, exeHash, testQuarantineDir, isElevSelfTest);
                    var childSw = Stopwatch.StartNew();
                    while (childSw.ElapsedMilliseconds < 15000 && Directory.Exists(testQuarantineDir))
                    {
                        Thread.Sleep(100);
                    }
                    if (Directory.Exists(testQuarantineDir))
                        throw new Exception("ScheduleSelfCleanup did not remove testQuarantineDir within 15s while outer parent handle was held.");
                    if (!Directory.Exists(testQuarantineOuter))
                        throw new Exception("Expected testQuarantineOuter to remain locked while held without FILE_SHARE_DELETE.");
                    Thread.Sleep(350);
                }
                finally
                {
                    SelfTestNative.CloseHandle(hOuterLock);
                }
                var cleanupSw = Stopwatch.StartNew();
                while (cleanupSw.ElapsedMilliseconds < 25000 && (Directory.Exists(testStageDir) || Directory.Exists(testQuietInstall) || Directory.Exists(testQuarantineDir) || Directory.Exists(testQuarantineOuter)))
                {
                    Thread.Sleep(150);
                }
                if (Directory.Exists(testStageDir) || Directory.Exists(testQuietInstall) || Directory.Exists(testQuarantineDir) || Directory.Exists(testQuarantineOuter))
                    throw new Exception("ScheduleSelfCleanup did not remove testStageDir, '&'-containing empty testQuietInstall, unlocked testQuarantineDir, and retried empty outer KeyKeyWin-PendingDelete within 25s (stageExists=" + Directory.Exists(testStageDir) + ", quietInstallExists=" + Directory.Exists(testQuietInstall) + ", quietExeExists=" + File.Exists(testQuietExe) + ", quarantineExists=" + Directory.Exists(testQuarantineDir) + ", quarantineOuterExists=" + Directory.Exists(testQuarantineOuter) + ").");

                // Verify ScheduleSelfCleanup with requireQuarantineAdminAcl=true refuses to delete an untrusted inherited-ACL quarantine dir.
                string testStageDir3 = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-untrustedq");
                string untrustedQOuter = Path.Combine(isolatedDir, "UntrustedQParent", "KeyKeyWin-PendingDelete");
                string untrustedQChild = Path.Combine(untrustedQOuter, "KeyKeyWin-PendingDelete-untrusted");
                string untrustedQFile = Path.Combine(untrustedQChild, "keep.txt");
                Directory.CreateDirectory(testStageDir3);
                Directory.CreateDirectory(untrustedQChild);
                File.WriteAllText(untrustedQFile, "keep", new UTF8Encoding(false));
                ScheduleSelfCleanup(testStageDir3, null, null, null, untrustedQChild, true);
                var untrustedSw = Stopwatch.StartNew();
                while (untrustedSw.ElapsedMilliseconds < 25000 && Directory.Exists(testStageDir3))
                {
                    Thread.Sleep(150);
                }
                Thread.Sleep(400);
                if (Directory.Exists(testStageDir3))
                    throw new Exception("ScheduleSelfCleanup did not remove testStageDir3 within 25s.");
                if (!File.Exists(untrustedQFile) || !Directory.Exists(untrustedQChild))
                    throw new Exception("ScheduleSelfCleanup erroneously deleted an untrusted inherited-ACL quarantine directory when requireQuarantineAdminAcl=true.");

                // Verify SHA-256 identity guard refuses to delete a newly reinstalled replacement KeyKeyUninstall.exe.
                string testStageDir2 = Path.Combine(isolatedDir, "KeyKeyWin-Uninst-reinstallguard");
                string testReinstallDir = Path.Combine(isolatedDir, "ReinstallGuardSim");
                string testReinstallExe = Path.Combine(testReinstallDir, "KeyKeyUninstall.exe");
                Directory.CreateDirectory(testStageDir2);
                Directory.CreateDirectory(testReinstallDir);
                File.WriteAllText(testReinstallExe, "exe-new-reinstall-v2", new UTF8Encoding(false));
                ScheduleSelfCleanup(testStageDir2, testReinstallExe, testReinstallDir, exeHash);
                var guardSw = Stopwatch.StartNew();
                while (guardSw.ElapsedMilliseconds < 25000 && Directory.Exists(testStageDir2))
                {
                    Thread.Sleep(150);
                }
                Thread.Sleep(600);
                if (Directory.Exists(testStageDir2))
                    throw new Exception("ScheduleSelfCleanup did not remove testStageDir2 within 25s.");
                if (!File.Exists(testReinstallExe))
                    throw new Exception("ScheduleSelfCleanup erroneously deleted a replacement KeyKeyUninstall.exe whose SHA-256 did not match!");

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

                // Hermetically verify production PowerShell install/uninstall cleanup helpers against isolated directory & HKCU test key.
                string selfDir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location) ?? "";
                var searchDirs = new System.Collections.Generic.List<string>();
                if (!string.IsNullOrEmpty(selfDir)) searchDirs.Add(selfDir);
                DirectoryInfo walk = !string.IsNullOrEmpty(selfDir) ? new DirectoryInfo(selfDir) : null;
                for (int up = 0; up < 3 && walk != null; ++up)
                {
                    searchDirs.Add(Path.Combine(walk.FullName, "Packaging", "Windows"));
                    walk = walk.Parent;
                }
                string installPs1 = null;
                string uninstallPs1 = null;
                foreach (string d in searchDirs)
                {
                    if (string.IsNullOrEmpty(d)) continue;
                    string iCand = Path.Combine(d, "Install-KeyKeyWin.ps1");
                    string uCand = Path.Combine(d, "Uninstall-KeyKeyWin.ps1");
                    if (File.Exists(iCand) && File.Exists(uCand))
                    {
                        installPs1 = iCand;
                        uninstallPs1 = uCand;
                        break;
                    }
                }
                if (string.IsNullOrEmpty(installPs1) || string.IsNullOrEmpty(uninstallPs1))
                    throw new Exception("Could not locate Install-KeyKeyWin.ps1 and Uninstall-KeyKeyWin.ps1 for uninstaller symmetry self-test.");
                string interopCs = Path.Combine(Path.GetDirectoryName(uninstallPs1), "TsfHotSwapInterop.cs");
                if (!File.Exists(interopCs))
                {
                    string repoInterop = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(uninstallPs1), "..", "..", "WindowsModern", "Installer", "TsfHotSwapInterop.cs"));
                    if (File.Exists(repoInterop)) interopCs = repoInterop;
                }
                if (!File.Exists(interopCs))
                    throw new Exception("Could not locate TsfHotSwapInterop.cs for uninstaller symmetry self-test.");

                string psHarnessPath = Path.Combine(isolatedDir, "verify_uninstaller_symmetry.ps1");
                string helperDllPath = Path.Combine(selfDir, "KeyKeyPhraseHelper.dll");
                if (!File.Exists(helperDllPath))
                    throw new Exception("KeyKeyPhraseHelper.dll not found next to KeyKeyUninstall.exe for locked-DLL uninstall regression test: " + helperDllPath);
                string regTestKeyName = "Software\\KeyKeyWin_UninstSelfTest_" + Process.GetCurrentProcess().Id.ToString(CultureInfo.InvariantCulture);
                string psHarness =
                    "param([string]$InstallPs1, [string]$UninstallPs1, [string]$InteropCs, [string]$IsoDir, [string]$RegSubKey, [string]$HelperDll)\r\n" +
                    "$ErrorActionPreference = 'Stop'\r\n" +
                    "if (-not ('KeyKeyWinNative.TsfHotSwapInterop' -as [type])) { Add-Type -Path $InteropCs }\r\n" +
                    "Add-Type -Namespace 'KKSecTest' -Name 'SddlProbe' -MemberDefinition @\"\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"advapi32.dll\", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]\r\n" +
                    "public static extern uint GetNamedSecurityInfoW(string name, int objType, uint secInfo, System.IntPtr owner, System.IntPtr grp, System.IntPtr dacl, System.IntPtr sacl, out System.IntPtr sd);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"advapi32.dll\", CharSet = System.Runtime.InteropServices.CharSet.Unicode, SetLastError = true)]\r\n" +
                    "public static extern bool ConvertSecurityDescriptorToStringSecurityDescriptorW(System.IntPtr sd, uint rev, uint secInfo, out System.IntPtr strSd, System.IntPtr len);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"kernel32.dll\")]\r\n" +
                    "public static extern System.IntPtr LocalFree(System.IntPtr hMem);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"kernel32.dll\", CharSet = System.Runtime.InteropServices.CharSet.Unicode, SetLastError = true)]\r\n" +
                    "public static extern System.IntPtr LoadLibraryW(string lpLibFileName);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"kernel32.dll\", SetLastError = true)]\r\n" +
                    "public static extern bool FreeLibrary(System.IntPtr hLibModule);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"kernel32.dll\", CharSet = System.Runtime.InteropServices.CharSet.Unicode, SetLastError = true)]\r\n" +
                    "public static extern System.IntPtr CreateFileW(string lpFileName, uint dwDesiredAccess, uint dwShareMode, System.IntPtr lpSecurityAttributes, uint dwCreationDisposition, uint dwFlagsAndAttributes, System.IntPtr hTemplateFile);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"kernel32.dll\", SetLastError = true)]\r\n" +
                    "public static extern bool CloseHandle(System.IntPtr hObject);\r\n" +
                    "[System.Runtime.InteropServices.DllImport(\"kernel32.dll\", SetLastError = true)]\r\n" +
                    "public static extern bool DeviceIoControl(System.IntPtr hDevice, uint dwIoControlCode, byte[] lpInBuffer, int nInBufferSize, System.IntPtr lpOutBuffer, int nOutBufferSize, out int lpBytesReturned, System.IntPtr lpOverlapped);\r\n" +
                    "public static void CreateJunction(string junctionPath, string targetDir) {\r\n" +
                    "  string printName = System.IO.Path.GetFullPath(targetDir).TrimEnd((char)92);\r\n" +
                    "  if (printName.Length == 2 && printName[1] == ':') printName += (char)92;\r\n" +
                    "  string subName = \"\\\\??\\\\\" + printName;\r\n" +
                    "  byte[] subBytes = System.Text.Encoding.Unicode.GetBytes(subName);\r\n" +
                    "  byte[] printBytes = System.Text.Encoding.Unicode.GetBytes(printName);\r\n" +
                    "  int totalLen = 16 + subBytes.Length + 2 + printBytes.Length + 2;\r\n" +
                    "  byte[] buf = new byte[totalLen];\r\n" +
                    "  System.Array.Copy(System.BitConverter.GetBytes((uint)0xA0000003), 0, buf, 0, 4);\r\n" +
                    "  System.Array.Copy(System.BitConverter.GetBytes((ushort)(totalLen - 8)), 0, buf, 4, 2);\r\n" +
                    "  System.Array.Copy(System.BitConverter.GetBytes((ushort)0), 0, buf, 8, 2);\r\n" +
                    "  System.Array.Copy(System.BitConverter.GetBytes((ushort)subBytes.Length), 0, buf, 10, 2);\r\n" +
                    "  System.Array.Copy(System.BitConverter.GetBytes((ushort)(subBytes.Length + 2)), 0, buf, 12, 2);\r\n" +
                    "  System.Array.Copy(System.BitConverter.GetBytes((ushort)printBytes.Length), 0, buf, 14, 2);\r\n" +
                    "  System.Array.Copy(subBytes, 0, buf, 16, subBytes.Length);\r\n" +
                    "  System.Array.Copy(printBytes, 0, buf, 16 + subBytes.Length + 2, printBytes.Length);\r\n" +
                    "  System.IO.Directory.CreateDirectory(junctionPath);\r\n" +
                    "  System.IntPtr hDir = CreateFileW(junctionPath, 0x40000000u, 0u, System.IntPtr.Zero, 3u, 0x02200000u, System.IntPtr.Zero);\r\n" +
                    "  if (hDir == System.IntPtr.Zero || hDir == new System.IntPtr(-1)) {\r\n" +
                    "    throw new System.IO.IOException(\"CreateFileW failed for junction '\" + junctionPath + \"' (Win32 \" + System.Runtime.InteropServices.Marshal.GetLastWin32Error() + \")\");\r\n" +
                    "  }\r\n" +
                    "  try {\r\n" +
                    "    int returned;\r\n" +
                    "    if (!DeviceIoControl(hDir, 0x000900A4u, buf, buf.Length, System.IntPtr.Zero, 0, out returned, System.IntPtr.Zero)) {\r\n" +
                    "      throw new System.IO.IOException(\"FSCTL_SET_REPARSE_POINT failed for junction '\" + junctionPath + \"' (Win32 \" + System.Runtime.InteropServices.Marshal.GetLastWin32Error() + \")\");\r\n" +
                    "    }\r\n" +
                    "  } finally {\r\n" +
                    "    CloseHandle(hDir);\r\n" +
                    "  }\r\n" +
                    "}\r\n" +
                    "public static string ReadSddl(string path, uint secInfo) {\r\n" +
                    "  System.IntPtr sd = System.IntPtr.Zero;\r\n" +
                    "  if (GetNamedSecurityInfoW(path, 1, secInfo, System.IntPtr.Zero, System.IntPtr.Zero, System.IntPtr.Zero, System.IntPtr.Zero, out sd) != 0 || sd == System.IntPtr.Zero) return \"\";\r\n" +
                    "  try {\r\n" +
                    "    System.IntPtr pStr = System.IntPtr.Zero;\r\n" +
                    "    if (!ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, 1, secInfo, out pStr, System.IntPtr.Zero) || pStr == System.IntPtr.Zero) return \"\";\r\n" +
                    "    try { return System.Runtime.InteropServices.Marshal.PtrToStringUni(pStr) ?? \"\"; } finally { LocalFree(pStr); }\r\n" +
                    "  } finally { LocalFree(sd); }\r\n" +
                    "}\r\n" +
                    "\"@\r\n" +
                    "function Import-AstFuncs([string]$Path, [string[]]$Names) {\r\n" +
                    "  $t=$null; $e=$null\r\n" +
                    "  $ast = [System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$t, [ref]$e)\r\n" +
                    "  if ($e -and $e.Count -gt 0) { throw \"Parse error in $Path\" }\r\n" +
                    "  $defs = $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and ($Names -contains $n.Name) }, $true)\r\n" +
                    "  if ($defs.Count -ne $Names.Count) { throw \"Missing expected functions in $Path\" }\r\n" +
                    "  return [scriptblock]::Create(($defs | ForEach-Object { $_.Extent.Text }) -join \"`n\")\r\n" +
                    "}\r\n" +
                    ". (Import-AstFuncs $InstallPs1 @('Initialize-KeyKeyUserDataPermissions','Register-KeyKeyCinAssociation','Register-KeyKeyUiHostAutorun'))\r\n" +
                    ". (Import-AstFuncs $UninstallPs1 @('Get-KeyKeyOwnedUserProfileLangSubKeys','Reset-KeyKeyUserDataPermissions','Restore-KeyKeyCinAssociation','Clear-UserExplorerCinCache','Remove-KeyKeyUiHostAutorun','Repair-KeyKeyUserHiveLanguageState','Initialize-KeyKeyPendingFileOps','Resolve-KeyKeyQuarantineBaseDir','New-KeyKeyProtectedQuarantineDir','Clear-StaleKeyKeyPendingDeleteDirs','Remove-KeyKeyInstallTree'))\r\n" +
                    "\r\n" +
                    "# 1. Locale-independent SDDL Install -> Uninstall (Preserve) -> Reinstall round-trip\r\n" +
                    "# Use %TEMP% (where the user holds Full Control / WRITE_OWNER, matching %APPDATA%\\KeyKey) so non-elevated CTest on D:\\ can set Low-IL.\r\n" +
                    "$ilBase = Join-Path ([IO.Path]::GetTempPath()) ('kk_uninst_il_' + [Guid]::NewGuid().ToString('N'))\r\n" +
                    "$ilUser = Join-Path $ilBase 'KeyKey'\r\n" +
                    "$ilMand = Join-Path $ilUser 'OVIMMandarinPackage'\r\n" +
                    "$ilDtGen = Join-Path $ilUser 'DataTables\\Generic'\r\n" +
                    "try {\r\n" +
                    "  New-Item -ItemType Directory -Path $ilMand -Force | Out-Null\r\n" +
                    "  New-Item -ItemType Directory -Path $ilDtGen -Force | Out-Null\r\n" +
                    "  $plistF = Join-Path $ilUser 'com.keykeywin.KeyKey.plist'\r\n" +
                    "  $dbF = Join-Path $ilMand 'SmartMandarinUserData.db'\r\n" +
                    "  $cinF = Join-Path $ilDtGen 'custom.cin'\r\n" +
                    "  [IO.File]::WriteAllText($plistF, '<plist/>')\r\n" +
                    "  [IO.File]::WriteAllText($dbF, 'db')\r\n" +
                    "  [IO.File]::WriteAllText($cinF, '%gen_inp')\r\n" +
                    "  # Phase A: Install sets Low-IL + S-1-15-2-1 on plist & SmartMandarinUserData.db, Medium-IL on DataTables\\Generic\\custom.cin\r\n" +
                    "  Initialize-KeyKeyUserDataPermissions -UserDataDir $ilUser\r\n" +
                    "  foreach ($f in @($plistF, $dbF)) {\r\n" +
                    "    $daclBefore = [KKSecTest.SddlProbe]::ReadSddl($f, 4)\r\n" +
                    "    $lblBefore = [KKSecTest.SddlProbe]::ReadSddl($f, 16)\r\n" +
                    "    if (($daclBefore -notmatch '(;AC\\)|S-1-15-2-1)') -or ($lblBefore -notmatch 'LW|S-1-16-4096')) {\r\n" +
                    "      throw \"Install missing expected S-1-15-2-1/Low-IL on $f`: dacl=$daclBefore lbl=$lblBefore\"\r\n" +
                    "    }\r\n" +
                    "  }\r\n" +
                    "  $cinLblInst = [KKSecTest.SddlProbe]::ReadSddl($cinF, 16)\r\n" +
                    "  if (($cinLblInst -match 'LW|S-1-16-4096') -or ($cinLblInst -notmatch 'ME|S-1-16-8192')) {\r\n" +
                    "    throw \"Install did not enforce Medium-IL on DataTables file $cinF`: lbl=$cinLblInst\"\r\n" +
                    "  }\r\n" +
                    "  # Phase B: Uninstall (Preserve) removes S-1-15-2-1 and raises all preserved files explicitly to Medium-IL\r\n" +
                    "  Reset-KeyKeyUserDataPermissions -UserDataDir $ilUser\r\n" +
                    "  foreach ($f in @($plistF, $dbF, $cinF)) {\r\n" +
                    "    $daclAfter = [KKSecTest.SddlProbe]::ReadSddl($f, 4)\r\n" +
                    "    $lblAfter = [KKSecTest.SddlProbe]::ReadSddl($f, 16)\r\n" +
                    "    if (($daclAfter -match '(;AC\\)|S-1-15-2-1)') -or ($lblAfter -match 'LW|S-1-16-4096') -or ($lblAfter -notmatch 'ME|S-1-16-8192')) {\r\n" +
                    "      throw \"Post-uninstall SDDL mismatch on $f`: dacl=$daclAfter lbl=$lblAfter\"\r\n" +
                    "    }\r\n" +
                    "  }\r\n" +
                    "  # Phase C: Reinstall over preserved Medium-IL files must lower plist AND SmartMandarinUserData.db back to Low-IL while keeping custom.cin Medium-IL\r\n" +
                    "  Initialize-KeyKeyUserDataPermissions -UserDataDir $ilUser\r\n" +
                    "  foreach ($f in @($plistF, $dbF)) {\r\n" +
                    "    $daclRe = [KKSecTest.SddlProbe]::ReadSddl($f, 4)\r\n" +
                    "    $lblRe = [KKSecTest.SddlProbe]::ReadSddl($f, 16)\r\n" +
                    "    if (($daclRe -notmatch '(;AC\\)|S-1-15-2-1)') -or ($lblRe -notmatch 'LW|S-1-16-4096')) {\r\n" +
                    "      throw \"Reinstall failed to restore S-1-15-2-1/Low-IL on preserved file $f`: dacl=$daclRe lbl=$lblRe\"\r\n" +
                    "    }\r\n" +
                    "  }\r\n" +
                    "  $cinLblRe = [KKSecTest.SddlProbe]::ReadSddl($cinF, 16)\r\n" +
                    "  if (($cinLblRe -match 'LW|S-1-16-4096') -or ($cinLblRe -notmatch 'ME|S-1-16-8192')) {\r\n" +
                    "    throw \"Reinstall failed to keep Medium-IL on DataTables file $cinF`: lbl=$cinLblRe\"\r\n" +
                    "  }\r\n" +
                    "} finally {\r\n" +
                    "  if (Test-Path -LiteralPath $ilBase) { Remove-Item -LiteralPath $ilBase -Recurse -Force -ErrorAction SilentlyContinue }\r\n" +
                    "}\r\n" +
                    "\r\n" +
                    "$hkcu = [Microsoft.Win32.Registry]::CurrentUser\r\n" +
                    "try { $hkcu.DeleteSubKeyTree($RegSubKey, $false) } catch { }\r\n" +
                    "try {\r\n" +
                    "  # 2a. Pre-existing LegacyCustomCinProgId with NO Content Type + REG_EXPAND_SZ PerceivedType -> exact restore\r\n" +
                    "  $clsExisting = $hkcu.CreateSubKey(\"$RegSubKey\\ClassesExisting\")\r\n" +
                    "  try {\r\n" +
                    "    $seed = $clsExisting.CreateSubKey('.cin')\r\n" +
                    "    try {\r\n" +
                    "      $seed.SetValue('', 'LegacyCustomCinProgId')\r\n" +
                    "      $seed.SetValue('PerceivedType', '%SystemRoot%\\custom', [Microsoft.Win32.RegistryValueKind]::ExpandString)\r\n" +
                    "    } finally { $seed.Dispose() }\r\n" +
                    "    $snapA = Register-KeyKeyCinAssociation -ClassesRoot $clsExisting -PrefExePath 'C:\\Program Files\\KeyKeyWin\\runtime-1\\KeyKeyPreferences.exe' -ExistingSnapshot @{}\r\n" +
                    "    $snapA2 = Register-KeyKeyCinAssociation -ClassesRoot $clsExisting -PrefExePath 'C:\\Program Files\\KeyKeyWin\\runtime-2\\KeyKeyPreferences.exe' -ExistingSnapshot $snapA\r\n" +
                    "    Restore-KeyKeyCinAssociation -ClassesRoot $clsExisting -Snapshot $snapA2\r\n" +
                    "    if ($null -ne $clsExisting.OpenSubKey('KeyKeyWin.CinFile', $false)) { throw 'KeyKeyWin.CinFile survived restore (case A)' }\r\n" +
                    "    $afterA = $clsExisting.OpenSubKey('.cin', $false)\r\n" +
                    "    if ($null -eq $afterA) { throw 'Pre-existing .cin key was erroneously deleted (case A)' }\r\n" +
                    "    try {\r\n" +
                    "      $noExp = [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames\r\n" +
                    "      if ([string]$afterA.GetValue('', '') -ne 'LegacyCustomCinProgId') { throw 'Default ProgId not restored to LegacyCustomCinProgId' }\r\n" +
                    "      if ($null -ne $afterA.GetValue('Content Type', $null)) { throw 'Captured-absent Content Type was not removed (case A)' }\r\n" +
                    "      if ([string]$afterA.GetValue('PerceivedType', '', $noExp) -ne '%SystemRoot%\\custom') { throw 'REG_EXPAND_SZ PerceivedType data not preserved verbatim' }\r\n" +
                    "      if ($afterA.GetValueKind('PerceivedType') -ne [Microsoft.Win32.RegistryValueKind]::ExpandString) { throw 'REG_EXPAND_SZ kind not preserved' }\r\n" +
                    "      if ($null -ne $afterA.OpenSubKey('OpenWithProgids', $false)) { throw 'Residual empty OpenWithProgids left on pre-existing .cin' }\r\n" +
                    "    } finally { $afterA.Dispose() }\r\n" +
                    "  } finally { $clsExisting.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 2b. Newer third-party edit to PerceivedType after install is preserved on uninstall\r\n" +
                    "  $clsEdited = $hkcu.CreateSubKey(\"$RegSubKey\\ClassesEdited\")\r\n" +
                    "  try {\r\n" +
                    "    $snapE = Register-KeyKeyCinAssociation -ClassesRoot $clsEdited -PrefExePath 'C:\\Program Files\\KeyKeyWin\\runtime-1\\KeyKeyPreferences.exe' -ExistingSnapshot @{}\r\n" +
                    "    $editK = $clsEdited.OpenSubKey('.cin', $true); try { $editK.SetValue('PerceivedType', 'document') } finally { $editK.Dispose() }\r\n" +
                    "    Restore-KeyKeyCinAssociation -ClassesRoot $clsEdited -Snapshot $snapE\r\n" +
                    "    $afterE = $clsEdited.OpenSubKey('.cin', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $afterE -or [string]$afterE.GetValue('PerceivedType', '') -ne 'document') { throw 'Newer third-party PerceivedType edit was overwritten' }\r\n" +
                    "    } finally { if ($afterE) { $afterE.Dispose() } }\r\n" +
                    "  } finally { $clsEdited.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 2c. Clean-PC .cin restoration (entire .cin key deleted cleanly)\r\n" +
                    "  $clsClean = $hkcu.CreateSubKey(\"$RegSubKey\\ClassesClean\")\r\n" +
                    "  try {\r\n" +
                    "    $snapB = Register-KeyKeyCinAssociation -ClassesRoot $clsClean -PrefExePath 'C:\\Program Files\\KeyKeyWin\\runtime-1\\KeyKeyPreferences.exe' -ExistingSnapshot @{}\r\n" +
                    "    Restore-KeyKeyCinAssociation -ClassesRoot $clsClean -Snapshot $snapB\r\n" +
                    "    if ($null -ne $clsClean.OpenSubKey('KeyKeyWin.CinFile', $false)) { throw 'KeyKeyWin.CinFile survived restore (case C)' }\r\n" +
                    "    if ($null -ne $clsClean.OpenSubKey('.cin', $false)) { throw 'Clean-PC .cin key was not deleted (case C)' }\r\n" +
                    "  } finally { $clsClean.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 2d. KeyKeyUIHost Run autorun registration and uninstall symmetry (unrelated Run entries preserved)\r\n" +
                    "  $runSym = $hkcu.CreateSubKey(\"$RegSubKey\\UiHostRunSymmetry\")\r\n" +
                    "  try {\r\n" +
                    "    $seedRun = $runSym.CreateSubKey('SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run')\r\n" +
                    "    try { $seedRun.SetValue('UnrelatedApp', '\"C:\\Other\\app.exe\"') } finally { $seedRun.Dispose() }\r\n" +
                    "    Register-KeyKeyUiHostAutorun -BaseRoot $runSym -UiHostExePath 'C:\\Program Files\\KeyKeyWin\\runtime-1\\KeyKeyUIHost.exe'\r\n" +
                    "    $checkRun = $runSym.OpenSubKey('SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ([string]$checkRun.GetValue('KeyKeyUIHost', '') -ne '\"C:\\Program Files\\KeyKeyWin\\runtime-1\\KeyKeyUIHost.exe\" --background') {\r\n" +
                    "        throw 'Register-KeyKeyUiHostAutorun did not write expected Run entry'\r\n" +
                    "      }\r\n" +
                    "    } finally { $checkRun.Dispose() }\r\n" +
                    "    Remove-KeyKeyUiHostAutorun -BaseRoots @($runSym)\r\n" +
                    "    $afterRun = $runSym.OpenSubKey('SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -ne $afterRun.GetValue('KeyKeyUIHost', $null)) { throw 'KeyKeyUIHost Run value survived Remove-KeyKeyUiHostAutorun' }\r\n" +
                    "      if ([string]$afterRun.GetValue('UnrelatedApp', '') -ne '\"C:\\Other\\app.exe\"') { throw 'Unrelated Run value was disturbed by Remove-KeyKeyUiHostAutorun' }\r\n" +
                    "    } finally { $afterRun.Dispose() }\r\n" +
                    "  } finally { $runSym.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 3 & 4. Explorer FileExts\\.cin cache + Cross-SID User Profile Languages, InputMethodOverride & Sole-Language Fallback\r\n" +
                    "  $tipClsid = '{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}'\r\n" +
                    "  $msQuick = '0404:{531FDEBF-9B4C-4A43-A2AA-960E8FCDC732}{6024B45F-5C54-11D4-B921-0080C882687E}'\r\n" +
                    "  $uHive = $hkcu.CreateSubKey(\"$RegSubKey\\UserHive\")\r\n" +
                    "  try {\r\n" +
                    "    $feOw = $uHive.CreateSubKey('Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.cin\\OpenWithProgids')\r\n" +
                    "    try { $feOw.SetValue('KeyKeyWin.CinFile', [byte[]]@()); $feOw.SetValue('LegacyCustomCinProgId', [byte[]]@()) } finally { $feOw.Dispose() }\r\n" +
                    "    $feOwl = $uHive.CreateSubKey('Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.cin\\OpenWithList')\r\n" +
                    "    try { $feOwl.SetValue('a', 'CinInstaller.exe'); $feOwl.SetValue('b', 'KeyKeyPreferences.exe'); $feOwl.SetValue('MRUList', 'ba') } finally { $feOwl.Dispose() }\r\n" +
                    "    $feUc = $uHive.CreateSubKey('Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.cin\\UserChoice')\r\n" +
                    "    try { $feUc.SetValue('ProgId', 'KeyKeyWin.CinFile') } finally { $feUc.Dispose() }\r\n" +
                    "    Clear-UserExplorerCinCache -UserHiveRoot $uHive\r\n" +
                    "    $feCheck = $uHive.OpenSubKey('Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.cin', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -ne $feCheck.OpenSubKey('UserChoice', $false)) { throw 'Stale KeyKeyWin.CinFile UserChoice not removed' }\r\n" +
                    "      $owC = $feCheck.OpenSubKey('OpenWithProgids', $false)\r\n" +
                    "      try { if ($null -ne $owC.GetValue('KeyKeyWin.CinFile', $null) -or $null -eq $owC.GetValue('LegacyCustomCinProgId', $null)) { throw 'FileExts OpenWithProgids cleanup failed' } } finally { $owC.Dispose() }\r\n" +
                    "      $owlC = $feCheck.OpenSubKey('OpenWithList', $false)\r\n" +
                    "      try { if ($null -ne $owlC.GetValue('b', $null) -or [string]$owlC.GetValue('MRUList', '') -ne 'a') { throw 'FileExts OpenWithList cleanup failed' } } finally { $owlC.Dispose() }\r\n" +
                    "    } finally { $feCheck.Dispose() }\r\n" +
                    "\r\n" +
                    "    $uTip = $uHive.CreateSubKey(\"Software\\Microsoft\\CTF\\TIP\\$tipClsid\")\r\n" +
                    "    $uTip.Dispose()\r\n" +
                    "    $up = $uHive.CreateSubKey('Control Panel\\International\\User Profile')\r\n" +
                    "    try {\r\n" +
                    "      $up.SetValue('Languages', [string[]]@('en-US', 'zh-Hant-HK'), [Microsoft.Win32.RegistryValueKind]::MultiString)\r\n" +
                    "      $up.SetValue('InputMethodOverride', \"0C04:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\")\r\n" +
                    "      $enS = $up.CreateSubKey('en-US'); try { $enS.SetValue('0409:00000409', 1) } finally { $enS.Dispose() }\r\n" +
                    "      $hkS = $up.CreateSubKey('zh-Hant-HK'); try { $hkS.SetValue(\"0C04:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", 1) } finally { $hkS.Dispose() }\r\n" +
                    "    } finally { $up.Dispose() }\r\n" +
                    "    Repair-KeyKeyUserHiveLanguageState -UserHiveRoot $uHive -TipClsid $tipClsid -AddedZhHk 1 -AddedZhTw 0 -FallbackHkTip $msQuick\r\n" +
                    "    if ($null -ne $uHive.OpenSubKey(\"Software\\Microsoft\\CTF\\TIP\\$tipClsid\", $false)) { throw 'Per-user CTF TIP key survived cleanup' }\r\n" +
                    "    $upAfter = $uHive.OpenSubKey('Control Panel\\International\\User Profile', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -ne $upAfter.GetValue('InputMethodOverride', $null)) { throw 'Dangling InputMethodOverride survived cleanup' }\r\n" +
                    "      $langsAfter = @($upAfter.GetValue('Languages'))\r\n" +
                    "      if ($langsAfter.Count -ne 1 -or $langsAfter[0] -ne 'en-US') { throw \"Expected Languages=@('en-US'), got $($langsAfter -join ',')\" }\r\n" +
                    "      if ($null -ne $upAfter.OpenSubKey('zh-Hant-HK', $false)) { throw 'Added zh-Hant-HK subkey survived cleanup' }\r\n" +
                    "    } finally { $upAfter.Dispose() }\r\n" +
                    "  } finally { $uHive.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 4b. Foreign-SID pre-removal sequence: InstallLayoutOrTipUserReg deletes KeyKey TIP BEFORE Repair-KeyKeyUserHiveLanguageState\r\n" +
                    "  # Kept zh-Hant-HK must receive Microsoft Quick fallback while unrelated empty zh-TW stays untouched.\r\n" +
                    "  $msBopo = '0404:{B115690A-EA02-48D5-A231-E3578D2FDF80}{B2F9C502-1742-11D4-9790-0080C882687E}'\r\n" +
                    "  $uSole = $hkcu.CreateSubKey(\"$RegSubKey\\UserHiveSoleHk\")\r\n" +
                    "  try {\r\n" +
                    "    $upS = $uSole.CreateSubKey('Control Panel\\International\\User Profile')\r\n" +
                    "    try {\r\n" +
                    "      $upS.SetValue('Languages', [string[]]@('zh-Hant-HK', 'zh-TW'), [Microsoft.Win32.RegistryValueKind]::MultiString)\r\n" +
                    "      $hkOnly = $upS.CreateSubKey('zh-Hant-HK'); try { $hkOnly.SetValue(\"0C04:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", 1) } finally { $hkOnly.Dispose() }\r\n" +
                    "      $twEmpty = $upS.CreateSubKey('zh-TW'); $twEmpty.Dispose()\r\n" +
                    "    } finally { $upS.Dispose() }\r\n" +
                    "    $preOwned = @(Get-KeyKeyOwnedUserProfileLangSubKeys -UserHiveRoot $uSole -TipClsid $tipClsid)\r\n" +
                    "    if ($preOwned.Count -ne 1 -or $preOwned[0] -ne 'zh-Hant-HK') { throw \"Expected preOwned=@('zh-Hant-HK'), got $($preOwned -join ',')\" }\r\n" +
                    "    # Simulate InstallLayoutOrTipUserReg(..., 0x21) removing KeyKey TIP prior to Repair-KeyKeyUserHiveLanguageState\r\n" +
                    "    $hkDel = $uSole.OpenSubKey('Control Panel\\International\\User Profile\\zh-Hant-HK', $true)\r\n" +
                    "    try { $hkDel.DeleteValue(\"0C04:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", $false) } finally { $hkDel.Dispose() }\r\n" +
                    "    Repair-KeyKeyUserHiveLanguageState -UserHiveRoot $uSole -TipClsid $tipClsid -AddedZhHk 0 -AddedZhTw 0 -FallbackHkTip $msQuick -FallbackTwTip $msBopo -PreRemovedLangSubKeys $preOwned\r\n" +
                    "    $hkAfter = $uSole.OpenSubKey('Control Panel\\International\\User Profile\\zh-Hant-HK', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $hkAfter -or $null -eq $hkAfter.GetValue($msQuick, $null)) { throw 'Pre-removed zh-HK foreign user was not given Microsoft Quick fallback TIP' }\r\n" +
                    "      if ([int]$hkAfter.GetValue('TransientLangId', 0) -ne 0x0404) { throw 'Pre-removed zh-HK fallback did not restore TransientLangId=0x0404' }\r\n" +
                    "    } finally { if ($hkAfter) { $hkAfter.Dispose() } }\r\n" +
                    "    $twAfter = $uSole.OpenSubKey('Control Panel\\International\\User Profile\\zh-TW', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -ne $twAfter -and $null -ne $twAfter.GetValue($msBopo, $null)) { throw 'Unrelated empty zh-TW subkey erroneously received fallback TIP' }\r\n" +
                    "    } finally { if ($twAfter) { $twAfter.Dispose() } }\r\n" +
                    "  } finally { $uSole.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 4c. Coexistence across uninstall: built-in MS Quick (0404:{531FDEBF-...}) and modded XP Quick (Preload E0200404) survive untouched\r\n" +
                    "  $uCoexist = $hkcu.CreateSubKey(\"$RegSubKey\\UserHiveCoexist\")\r\n" +
                    "  try {\r\n" +
                    "    $upC = $uCoexist.CreateSubKey('Control Panel\\International\\User Profile')\r\n" +
                    "    try {\r\n" +
                    "      $upC.SetValue('Languages', [string[]]@('en-US', 'zh-Hant-HK'), [Microsoft.Win32.RegistryValueKind]::MultiString)\r\n" +
                    "      $hkC = $upC.CreateSubKey('zh-Hant-HK')\r\n" +
                    "      try {\r\n" +
                    "        $hkC.SetValue('TransientLangId', 0x0404, [Microsoft.Win32.RegistryValueKind]::DWord)\r\n" +
                    "        $hkC.SetValue($msQuick, 1, [Microsoft.Win32.RegistryValueKind]::DWord)\r\n" +
                    "        $hkC.SetValue(\"0404:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", 2, [Microsoft.Win32.RegistryValueKind]::DWord)\r\n" +
                    "      } finally { $hkC.Dispose() }\r\n" +
                    "    } finally { $upC.Dispose() }\r\n" +
                    "    $plC = $uCoexist.CreateSubKey('Keyboard Layout\\Preload')\r\n" +
                    "    try { $plC.SetValue('1', '00000409'); $plC.SetValue('2', 'E0200404') } finally { $plC.Dispose() }\r\n" +
                    "    Repair-KeyKeyUserHiveLanguageState -UserHiveRoot $uCoexist -TipClsid $tipClsid -AddedZhHk 0 -AddedZhTw 0 -FallbackHkTip $msQuick -FallbackTwTip $msBopo\r\n" +
                    "    $hkCAfter = $uCoexist.OpenSubKey('Control Panel\\International\\User Profile\\zh-Hant-HK', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $hkCAfter -or $null -eq $hkCAfter.GetValue($msQuick, $null)) { throw 'MS Quick did not survive KeyKey uninstall' }\r\n" +
                    "      if ($null -ne $hkCAfter.GetValue(\"0404:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", $null)) { throw 'KeyKey 0404 TIP survived uninstall' }\r\n" +
                    "    } finally { if ($hkCAfter) { $hkCAfter.Dispose() } }\r\n" +
                    "    $plCAfter = $uCoexist.OpenSubKey('Keyboard Layout\\Preload', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $plCAfter -or [string]$plCAfter.GetValue('2', '') -ne 'E0200404') { throw 'Modded XP Quick Preload E0200404 did not survive KeyKey uninstall' }\r\n" +
                    "    } finally { if ($plCAfter) { $plCAfter.Dispose() } }\r\n" +
                    "  } finally { $uCoexist.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 4d. Modded XP Quick only in Preload (E0200404) with zero other TIPs under zh-Hant-HK: KeyKey uninstall keeps zh-Hant-HK without pruning or adding MS Quick\r\n" +
                    "  $uXpOnly = $hkcu.CreateSubKey(\"$RegSubKey\\UserHiveXpOnly\")\r\n" +
                    "  try {\r\n" +
                    "    $upX = $uXpOnly.CreateSubKey('Control Panel\\International\\User Profile')\r\n" +
                    "    try {\r\n" +
                    "      $upX.SetValue('Languages', [string[]]@('en-US', 'zh-Hant-HK'), [Microsoft.Win32.RegistryValueKind]::MultiString)\r\n" +
                    "      $hkX = $upX.CreateSubKey('zh-Hant-HK')\r\n" +
                    "      try { $hkX.SetValue(\"0404:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", 1, [Microsoft.Win32.RegistryValueKind]::DWord) } finally { $hkX.Dispose() }\r\n" +
                    "    } finally { $upX.Dispose() }\r\n" +
                    "    $plX = $uXpOnly.CreateSubKey('Keyboard Layout\\Preload')\r\n" +
                    "    try { $plX.SetValue('1', '00000409'); $plX.SetValue('2', 'E0200404') } finally { $plX.Dispose() }\r\n" +
                    "    Repair-KeyKeyUserHiveLanguageState -UserHiveRoot $uXpOnly -TipClsid $tipClsid -AddedZhHk 1 -AddedZhTw 0 -FallbackHkTip $msQuick -FallbackTwTip $msBopo\r\n" +
                    "    $upXAfter = $uXpOnly.OpenSubKey('Control Panel\\International\\User Profile', $false)\r\n" +
                    "    try {\r\n" +
                    "      $langsX = @($upXAfter.GetValue('Languages', @()))\r\n" +
                    "      if ($langsX -notcontains 'zh-Hant-HK') { throw 'zh-Hant-HK was dropped from Languages despite modded XP Quick E0200404 in Preload' }\r\n" +
                    "    } finally { if ($upXAfter) { $upXAfter.Dispose() } }\r\n" +
                    "    $hkXAfter = $uXpOnly.OpenSubKey('Control Panel\\International\\User Profile\\zh-Hant-HK', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $hkXAfter) { throw 'zh-Hant-HK was pruned despite modded XP Quick E0200404 in Preload' }\r\n" +
                    "      if ($null -ne $hkXAfter.GetValue(\"0404:$tipClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\", $null)) { throw 'KeyKey 0404 TIP survived XP-only uninstall' }\r\n" +
                    "      if ($null -ne $hkXAfter.GetValue($msQuick, $null)) { throw 'Unexpected MS Quick fallback added when modded XP Quick E0200404 already exists' }\r\n" +
                    "    } finally { if ($hkXAfter) { $hkXAfter.Dispose() } }\r\n" +
                    "    $plXAfter = $uXpOnly.OpenSubKey('Keyboard Layout\\Preload', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $plXAfter -or [string]$plXAfter.GetValue('2', '') -ne 'E0200404') { throw 'Modded XP Quick Preload E0200404 did not survive XP-only KeyKey uninstall' }\r\n" +
                    "    } finally { if ($plXAfter) { $plXAfter.Dispose() } }\r\n" +
                    "  } finally { $uXpOnly.Dispose() }\r\n" +
                    "\r\n" +
                    "  # 4e. Rotated per-runtime KeyKey CLSID ({B87C6A12-3D49-4F52-...}) is cleanly detected and removed even when -TipClsid is legacy, preserving MS Quick & XP Quick\r\n" +
                    "  $rotClsid = '{B87C6A12-3D49-4F52-9A3D-1F8E7B42C605}'\r\n" +
                    "  $rotTipId = \"0404:$rotClsid{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}\"\r\n" +
                    "  $uRot = $hkcu.CreateSubKey(\"$RegSubKey\\UserHiveRotatedClsid\")\r\n" +
                    "  try {\r\n" +
                    "    $rotTipK = $uRot.CreateSubKey(\"Software\\Microsoft\\CTF\\TIP\\$rotClsid\"); $rotTipK.Dispose()\r\n" +
                    "    $upR = $uRot.CreateSubKey('Control Panel\\International\\User Profile')\r\n" +
                    "    try {\r\n" +
                    "      $upR.SetValue('Languages', [string[]]@('en-US', 'zh-Hant-HK'), [Microsoft.Win32.RegistryValueKind]::MultiString)\r\n" +
                    "      $upR.SetValue('InputMethodOverride', $rotTipId)\r\n" +
                    "      $hkR = $upR.CreateSubKey('zh-Hant-HK')\r\n" +
                    "      try {\r\n" +
                    "        $hkR.SetValue('TransientLangId', 0x0404, [Microsoft.Win32.RegistryValueKind]::DWord)\r\n" +
                    "        $hkR.SetValue($msQuick, 1, [Microsoft.Win32.RegistryValueKind]::DWord)\r\n" +
                    "        $hkR.SetValue($rotTipId, 2, [Microsoft.Win32.RegistryValueKind]::DWord)\r\n" +
                    "      } finally { $hkR.Dispose() }\r\n" +
                    "    } finally { $upR.Dispose() }\r\n" +
                    "    $plR = $uRot.CreateSubKey('Keyboard Layout\\Preload')\r\n" +
                    "    try { $plR.SetValue('1', '00000409'); $plR.SetValue('2', 'E0200404') } finally { $plR.Dispose() }\r\n" +
                    "    $rotOwned = @(Get-KeyKeyOwnedUserProfileLangSubKeys -UserHiveRoot $uRot -TipClsid $tipClsid)\r\n" +
                    "    if ($rotOwned.Count -ne 1 -or $rotOwned[0] -ne 'zh-Hant-HK') { throw \"Case 4e: Expected rotated CLSID owned=@('zh-Hant-HK'), got $($rotOwned -join ',')\" }\r\n" +
                    "    Repair-KeyKeyUserHiveLanguageState -UserHiveRoot $uRot -TipClsid $tipClsid -AddedZhHk 0 -AddedZhTw 0 -FallbackHkTip $msQuick -FallbackTwTip $msBopo\r\n" +
                    "    if ($null -ne $uRot.OpenSubKey(\"Software\\Microsoft\\CTF\\TIP\\$rotClsid\", $false)) { throw 'Case 4e: Rotated CTF TIP subkey survived uninstall' }\r\n" +
                    "    $upRAfter = $uRot.OpenSubKey('Control Panel\\International\\User Profile', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -ne $upRAfter.GetValue('InputMethodOverride', $null)) { throw 'Case 4e: Rotated InputMethodOverride survived uninstall' }\r\n" +
                    "      $hkRAfter = $upRAfter.OpenSubKey('zh-Hant-HK', $false)\r\n" +
                    "      try {\r\n" +
                    "        if ($null -eq $hkRAfter -or $null -eq $hkRAfter.GetValue($msQuick, $null)) { throw 'Case 4e: MS Quick did not survive rotated CLSID uninstall' }\r\n" +
                    "        if ($null -ne $hkRAfter.GetValue($rotTipId, $null)) { throw 'Case 4e: Rotated KeyKey TIP value survived uninstall' }\r\n" +
                    "      } finally { if ($hkRAfter) { $hkRAfter.Dispose() } }\r\n" +
                    "    } finally { if ($upRAfter) { $upRAfter.Dispose() } }\r\n" +
                    "    $plRAfter = $uRot.OpenSubKey('Keyboard Layout\\Preload', $false)\r\n" +
                    "    try {\r\n" +
                    "      if ($null -eq $plRAfter -or [string]$plRAfter.GetValue('2', '') -ne 'E0200404') { throw 'Case 4e: XP Quick Preload E0200404 did not survive rotated CLSID uninstall' }\r\n" +
                    "    } finally { if ($plRAfter) { $plRAfter.Dispose() } }\r\n" +
                    "  } finally { $uRot.Dispose() }\r\n" +
                    "} finally {\r\n" +
                    "  try { $hkcu.DeleteSubKeyTree($RegSubKey, $false) } catch { }\r\n" +
                    "}\r\n" +
                    "\r\n" +
                    "# 5 & 6. MoveFileExDeleteOnReboot IntPtr.Zero contract + live mapped DLL & running EXE immediate InstallDir removal\r\n" +
                    "Initialize-KeyKeyPendingFileOps\r\n" +
                    "$mDel = [KeyKeyWinNative.PendingFileOps].GetMethod('MoveFileExDeleteOnReboot')\r\n" +
                    "if ($null -eq $mDel -or $mDel.GetParameters()[1].ParameterType -ne [System.IntPtr]) {\r\n" +
                    "  throw 'MoveFileExDeleteOnReboot parameter 1 must be System.IntPtr so PowerShell cannot coerce $null to empty string'\r\n" +
                    "}\r\n" +
                    "$lockBase = Join-Path ([IO.Path]::GetTempPath()) ('kk_uninst_lock_' + [Guid]::NewGuid().ToString('N'))\r\n" +
                    "$simInstall = Join-Path $lockBase 'KeyKeyWin'\r\n" +
                    "$simRt = Join-Path $simInstall 'runtime-20261215-054207'\r\n" +
                    "$simQBase = Join-Path $lockBase 'QuarantineBase'\r\n" +
                    "$hMod = [System.IntPtr]::Zero\r\n" +
                    "$waitProc = $null\r\n" +
                    "try {\r\n" +
                    "  New-Item -ItemType Directory -Path $simRt -Force | Out-Null\r\n" +
                    "  New-Item -ItemType Directory -Path $simQBase -Force | Out-Null\r\n" +
                    "  $probeFile = Join-Path $lockBase 'reboot_probe.tmp'\r\n" +
                    "  [IO.File]::WriteAllText($probeFile, 'probe')\r\n" +
                    "  $isElev = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)\r\n" +
                    "  if (-not $isElev) {\r\n" +
                    "    $okProbe = [KeyKeyWinNative.PendingFileOps]::MoveFileExDeleteOnReboot($probeFile, [System.IntPtr]::Zero, 0x4)\r\n" +
                    "    $probeErr = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()\r\n" +
                    "    if ($okProbe -or $probeErr -eq 3 -or $probeErr -ne 5) {\r\n" +
                    "      throw \"Expected non-admin MoveFileExDeleteOnReboot(IntPtr.Zero, 0x4) to reach Session Manager (Win32 error 5, never 3); got ok=$okProbe err=$probeErr\"\r\n" +
                    "    }\r\n" +
                    "  }\r\n" +
                    "  Remove-Item -LiteralPath $probeFile -Force -ErrorAction SilentlyContinue\r\n" +
                    "\r\n" +
                    "  $simDll = Join-Path $simRt 'KeyKeyTSF64.dll'\r\n" +
                    "  $simExe = Join-Path $simInstall 'KeyKeyUninstall.exe'\r\n" +
                    "  $simKlm = Join-Path $simRt 'KeyKeyLexicon.klm'\r\n" +
                    "  Copy-Item -LiteralPath $HelperDll -Destination $simDll -Force\r\n" +
                    "  Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\\ping.exe') -Destination $simExe -Force\r\n" +
                    "  [IO.File]::WriteAllText($simKlm, 'klm')\r\n" +
                    "  $hMod = [KKSecTest.SddlProbe]::LoadLibraryW($simDll)\r\n" +
                    "  if ($hMod -eq [System.IntPtr]::Zero) { throw ('LoadLibraryW failed on simulated DLL: Win32 ' + [Runtime.InteropServices.Marshal]::GetLastWin32Error()) }\r\n" +
                    "  $waitProc = Start-Process -FilePath $simExe -ArgumentList '127.0.0.1 -n 6' -PassThru -WindowStyle Hidden\r\n" +
                    "  Start-Sleep -Milliseconds 250\r\n" +
                    "  if ($waitProc.HasExited) { throw 'Simulated running KeyKeyUninstall.exe exited prematurely before lock test' }\r\n" +
                    "  $treeRes = Remove-KeyKeyInstallTree -TargetInstallDir $simInstall -QuarantineBaseDir $simQBase -ApplyAdminAcl:$false -SkipRebootScheduleForTest\r\n" +
                    "  if ((Test-Path -LiteralPath $simInstall) -or (-not $treeRes.InstallDirRemoved)) {\r\n" +
                    "    throw 'Remove-KeyKeyInstallTree failed to delete InstallDir immediately while DLL was mapped and EXE was running'\r\n" +
                    "  }\r\n" +
                    "  if ([string]::IsNullOrWhiteSpace($treeRes.QuarantineDir) -or (-not (Test-Path -LiteralPath $treeRes.QuarantineDir))) {\r\n" +
                    "    throw 'Remove-KeyKeyInstallTree did not return an existing QuarantineDir for locked binaries'\r\n" +
                    "  }\r\n" +
                    "  $qFiles = @(Get-ChildItem -LiteralPath $treeRes.QuarantineDir -File -Force)\r\n" +
                    "  if ($qFiles.Count -ne 2) { throw ('Expected 2 quarantined locked binaries (DLL + EXE), got ' + $qFiles.Count) }\r\n" +
                    "  [void][KKSecTest.SddlProbe]::FreeLibrary($hMod); $hMod = [System.IntPtr]::Zero\r\n" +
                    "  Stop-Process -Id $waitProc.Id -Force -ErrorAction SilentlyContinue; $waitProc.WaitForExit(); $waitProc = $null\r\n" +
                    "  Clear-StaleKeyKeyPendingDeleteDirs -BaseDir $simQBase -RequireAdminOwner:$false\r\n" +
                    "  if (Test-Path -LiteralPath $treeRes.QuarantineDir) { throw 'Clear-StaleKeyKeyPendingDeleteDirs failed to remove unlocked quarantine dir' }\r\n" +
                    "\r\n" +
                    "  # 6b. Cross-drive quarantine root resolution, dedicated outer container cleanup & failure fallback\r\n" +
                    "  $qSame = Resolve-KeyKeyQuarantineBaseDir -TargetInstallDir 'C:\\Program Files\\KeyKeyWin' -SystemTempDir 'C:\\Windows\\Temp'\r\n" +
                    "  if ($qSame -ine 'C:\\Windows\\Temp') { throw \"Expected same-volume quarantine 'C:\\Windows\\Temp', got '$qSame'\" }\r\n" +
                    "  $qCross = Resolve-KeyKeyQuarantineBaseDir -TargetInstallDir 'C:\\Apps\\KeyKeyWin' -SystemTempDir 'Z:\\Windows\\Temp'\r\n" +
                    "  if ($qCross -ine 'C:\\KeyKeyWin-PendingDelete') { throw \"Expected cross-volume quarantine 'C:\\KeyKeyWin-PendingDelete', got '$qCross'\" }\r\n" +
                    "  $qExpl = Resolve-KeyKeyQuarantineBaseDir -TargetInstallDir 'C:\\Apps\\KeyKeyWin' -ExplicitQuarantineRoot 'E:\\CustomQ' -SystemTempDir 'Z:\\Windows\\Temp'\r\n" +
                    "  if ($qExpl -ine 'E:\\CustomQ') { throw \"Expected explicit quarantine 'E:\\CustomQ', got '$qExpl'\" }\r\n" +
                    "  $qUnc = Resolve-KeyKeyQuarantineBaseDir -TargetInstallDir '\\\\server\\share\\KeyKeyWin' -SystemTempDir 'C:\\Windows\\Temp'\r\n" +
                    "  if ($qUnc -ine 'C:\\Windows\\Temp') { throw \"Expected UNC fallback quarantine 'C:\\Windows\\Temp', got '$qUnc'\" }\r\n" +
                    "  $simDedBase = Join-Path $lockBase 'KeyKeyWin-PendingDelete'\r\n" +
                    "  $simDedChild = New-KeyKeyProtectedQuarantineDir -BaseDir $simDedBase -ApplyAdminOnlyAcl:$false\r\n" +
                    "  if (-not (Test-Path -LiteralPath $simDedChild)) { throw 'New-KeyKeyProtectedQuarantineDir did not create dedicated child dir' }\r\n" +
                    "  Clear-StaleKeyKeyPendingDeleteDirs -BaseDir $simDedBase -RequireAdminOwner:$false\r\n" +
                    "  if ((Test-Path -LiteralPath $simDedChild) -or (Test-Path -LiteralPath $simDedBase)) { throw 'Clear-StaleKeyKeyPendingDeleteDirs failed to remove empty outer KeyKeyWin-PendingDelete container' }\r\n" +
                    "\r\n" +
                    "  # 6c. Child directory junction skip (CWE-59, literal %USERNAME% path via FSCTL_SET_REPARSE_POINT) & untrusted pre-created owner rejection (CWE-282)\r\n" +
                    "  $juncLitBase = Join-Path $lockBase 'Junc%USERNAME%Lit'\r\n" +
                    "  $victimDir = Join-Path $juncLitBase 'JunctionVictim'\r\n" +
                    "  New-Item -ItemType Directory -Path $victimDir -Force | Out-Null\r\n" +
                    "  $victimFile = Join-Path $victimDir 'keep.txt'\r\n" +
                    "  [IO.File]::WriteAllText($victimFile, 'secret')\r\n" +
                    "  $juncOuter = Join-Path $juncLitBase 'KeyKeyWin-PendingDelete'\r\n" +
                    "  New-Item -ItemType Directory -Path $juncOuter -Force | Out-Null\r\n" +
                    "  $juncChild = Join-Path $juncOuter 'KeyKeyWin-PendingDelete-junc'\r\n" +
                    "  try {\r\n" +
                    "    [KKSecTest.SddlProbe]::CreateJunction($juncChild, $victimDir)\r\n" +
                    "    if ((([IO.File]::GetAttributes($juncChild) -band [IO.FileAttributes]::ReparsePoint) -eq 0) -or (-not [IO.File]::Exists((Join-Path $juncChild 'keep.txt')))) {\r\n" +
                    "      throw 'Failed to create or resolve literal-path test directory junction via FSCTL_SET_REPARSE_POINT'\r\n" +
                    "    }\r\n" +
                    "    Clear-StaleKeyKeyPendingDeleteDirs -BaseDir $juncOuter -RequireAdminOwner:$false\r\n" +
                    "    if (-not (Test-Path -LiteralPath $victimFile)) { throw 'Clear-StaleKeyKeyPendingDeleteDirs traversed child junction and deleted victim file!' }\r\n" +
                    "    if (-not (Test-Path -LiteralPath $juncChild)) { throw 'Clear-StaleKeyKeyPendingDeleteDirs did not skip child directory junction' }\r\n" +
                    "  } finally {\r\n" +
                    "    if ([IO.Directory]::Exists($juncChild)) { try { [IO.Directory]::Delete($juncChild, $false) } catch { } }\r\n" +
                    "    if ([IO.Directory]::Exists($juncOuter)) { try { [IO.Directory]::Delete($juncOuter, $false) } catch { } }\r\n" +
                    "  }\r\n" +
                    "  if (-not $isElev) {\r\n" +
                    "    $untrustedOuter = Join-Path $lockBase 'KeyKeyWin-PendingDelete'\r\n" +
                    "    New-Item -ItemType Directory -Path $untrustedOuter -Force | Out-Null\r\n" +
                    "    $ownerRejected = $false\r\n" +
                    "    try {\r\n" +
                    "      [void](New-KeyKeyProtectedQuarantineDir -BaseDir $untrustedOuter -ApplyAdminOnlyAcl:$true)\r\n" +
                    "    } catch {\r\n" +
                    "      if (($_.Exception -is [System.UnauthorizedAccessException]) -or ($_.Exception.InnerException -is [System.UnauthorizedAccessException])) {\r\n" +
                    "        $ownerRejected = $true\r\n" +
                    "      } else {\r\n" +
                    "        throw\r\n" +
                    "      }\r\n" +
                    "    } finally {\r\n" +
                    "      if ([IO.Directory]::Exists($untrustedOuter)) { try { [IO.Directory]::Delete($untrustedOuter, $false) } catch { } }\r\n" +
                    "    }\r\n" +
                    "    if (-not $ownerRejected) { throw 'New-KeyKeyProtectedQuarantineDir failed to reject pre-created non-admin-owned KeyKeyWin-PendingDelete' }\r\n" +
                    "    $untrustedSweepOuter = Join-Path $lockBase 'KeyKeyWin-PendingDelete'\r\n" +
                    "    $untrustedSweepChild = Join-Path $untrustedSweepOuter 'KeyKeyWin-PendingDelete-untrusted'\r\n" +
                    "    $untrustedSweepFile = Join-Path $untrustedSweepChild 'keep.txt'\r\n" +
                    "    New-Item -ItemType Directory -Path $untrustedSweepChild -Force | Out-Null\r\n" +
                    "    [IO.File]::WriteAllText($untrustedSweepFile, 'keep')\r\n" +
                    "    try {\r\n" +
                    "      Clear-StaleKeyKeyPendingDeleteDirs -BaseDir $untrustedSweepOuter\r\n" +
                    "      if ((-not (Test-Path -LiteralPath $untrustedSweepFile)) -or (-not (Test-Path -LiteralPath $untrustedSweepChild)) -or (-not (Test-Path -LiteralPath $untrustedSweepOuter))) {\r\n" +
                    "        throw 'Clear-StaleKeyKeyPendingDeleteDirs modified or deleted untrusted non-admin-owned KeyKeyWin-PendingDelete tree'\r\n" +
                    "      }\r\n" +
                    "    } finally {\r\n" +
                    "      if (Test-Path -LiteralPath $untrustedSweepOuter) { Remove-Item -LiteralPath $untrustedSweepOuter -Recurse -Force -ErrorAction SilentlyContinue }\r\n" +
                    "    }\r\n" +
                    "    $sharedParent = Join-Path $lockBase 'SharedTempSim'\r\n" +
                    "    $untrustedSharedChild = Join-Path $sharedParent 'KeyKeyWin-PendingDelete-untrusted'\r\n" +
                    "    $untrustedSharedFile = Join-Path $untrustedSharedChild 'keep2.txt'\r\n" +
                    "    New-Item -ItemType Directory -Path $untrustedSharedChild -Force | Out-Null\r\n" +
                    "    [IO.File]::WriteAllText($untrustedSharedFile, 'keep2')\r\n" +
                    "    try {\r\n" +
                    "      Clear-StaleKeyKeyPendingDeleteDirs -BaseDir $sharedParent\r\n" +
                    "      if ((-not (Test-Path -LiteralPath $untrustedSharedFile)) -or (-not (Test-Path -LiteralPath $untrustedSharedChild))) {\r\n" +
                    "        throw 'Clear-StaleKeyKeyPendingDeleteDirs modified or deleted untrusted non-admin-owned child under shared temp parent'\r\n" +
                    "      }\r\n" +
                    "    } finally {\r\n" +
                    "      if (Test-Path -LiteralPath $sharedParent) { Remove-Item -LiteralPath $sharedParent -Recurse -Force -ErrorAction SilentlyContinue }\r\n" +
                    "    }\r\n" +
                    "  }\r\n" +
                    "  $badQFile = Join-Path $lockBase 'blocked_qbase.tmp'\r\n" +
                    "  [IO.File]::WriteAllText($badQFile, 'x')\r\n" +
                    "  $simInstallFail = Join-Path $lockBase 'KeyKeyWinFailQ'\r\n" +
                    "  New-Item -ItemType Directory -Path $simInstallFail -Force | Out-Null\r\n" +
                    "  $lockedFile = Join-Path $simInstallFail 'locked.bin'\r\n" +
                    "  $lockFs = [IO.File]::Open($lockedFile, [IO.FileMode]::Create, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)\r\n" +
                    "  try {\r\n" +
                    "    $qWarn = @()\r\n" +
                    "    $failRes = Remove-KeyKeyInstallTree -TargetInstallDir $simInstallFail -QuarantineBaseDir $badQFile -ApplyAdminAcl:$false -SkipRebootScheduleForTest -WarningVariable qWarn -WarningAction SilentlyContinue\r\n" +
                    "    if (-not [string]::IsNullOrWhiteSpace($failRes.QuarantineDir)) { throw 'Expected empty QuarantineDir when quarantine base creation fails' }\r\n" +
                    "    if ($failRes.InstallDirRemoved -or (-not (Test-Path -LiteralPath $simInstallFail))) { throw 'Expected InstallDir to remain for Pass 3 reboot fallback when locked file cannot be quarantined' }\r\n" +
                    "    if ($qWarn.Count -lt 1) { throw 'Expected warning when quarantine base creation falls back to Pass 3' }\r\n" +
                    "  } finally {\r\n" +
                    "    $lockFs.Dispose()\r\n" +
                    "  }\r\n" +
                    "} finally {\r\n" +
                    "  if ($hMod -ne [System.IntPtr]::Zero) { [void][KKSecTest.SddlProbe]::FreeLibrary($hMod) }\r\n" +
                    "  if ($waitProc -and -not $waitProc.HasExited) { Stop-Process -Id $waitProc.Id -Force -ErrorAction SilentlyContinue; $waitProc.WaitForExit() }\r\n" +
                    "  if (Test-Path -LiteralPath $lockBase) { Remove-Item -LiteralPath $lockBase -Recurse -Force -ErrorAction SilentlyContinue }\r\n" +
                    "}\r\n";
                File.WriteAllText(psHarnessPath, psHarness, new UTF8Encoding(false));
                string psErr;
                int psRc = RunHiddenPowerShell(
                    "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + QuoteArg(psHarnessPath) +
                    " -InstallPs1 " + QuoteArg(installPs1) +
                    " -UninstallPs1 " + QuoteArg(uninstallPs1) +
                    " -InteropCs " + QuoteArg(interopCs) +
                    " -IsoDir " + QuoteArg(isolatedDir) +
                    " -RegSubKey " + QuoteArg(regTestKeyName) +
                    " -HelperDll " + QuoteArg(helperDllPath),
                    out psErr);
                if (psRc != 0)
                    throw new Exception("Uninstaller symmetry PowerShell self-test failed (rc=" + psRc + "): " + psErr);

                // Adversarial CS1668 regression check: verify Install-KeyKeyWin.ps1 & Uninstall-KeyKeyWin.ps1
                // Invoke-KeyKeyAddType and standalone Initialize-KeyKeyPendingFileOps succeed under poisoned
                // LIB='%LIB%;C:\NonExistent_KeyKey_CS1668_Test' and restore $env:LIB verbatim.
                const string poisonedLib = @"%LIB%;C:\NonExistent_KeyKey_CS1668_Test";
                string psExePath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), @"WindowsPowerShell\v1.0\powershell.exe");
                if (!File.Exists(psExePath)) psExePath = "powershell.exe";

                string libTestScript1 = Path.Combine(isolatedDir, "verify_lib_guard_main.ps1");
                File.WriteAllText(
                    libTestScript1,
                    "param([string]$InstallPs1, [string]$UninstallPs1, [string]$InteropCs, [string]$ExpectedLib)\r\n" +
                    "$ErrorActionPreference = 'Stop'\r\n" +
                    "if ($env:LIB -ne $ExpectedLib) { throw \"Expected poisoned LIB on entry; got '$env:LIB'\" }\r\n" +
                    "function Import-SingleFunc([string]$Path, [string]$Name) {\r\n" +
                    "  $t=$null; $e=$null\r\n" +
                    "  $ast = [System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$t, [ref]$e)\r\n" +
                    "  if ($e -and $e.Count -gt 0) { throw \"Parse error in $Path\" }\r\n" +
                    "  $fn = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $Name }, $true)\r\n" +
                    "  if ($null -eq $fn) { throw \"Missing $Name in $Path\" }\r\n" +
                    "  return [scriptblock]::Create($fn.Extent.Text)\r\n" +
                    "}\r\n" +
                    ". (Import-SingleFunc $InstallPs1 'Invoke-KeyKeyAddType')\r\n" +
                    "Invoke-KeyKeyAddType { Add-Type -Path $InteropCs }\r\n" +
                    "if (-not ('KeyKeyWinNative.TsfHotSwapInterop' -as [type]) -or -not ('KeyKeyWinNative.InputTipInterop' -as [type]) -or -not ('KeyKeyWinNative.ShellAssocInterop' -as [type]) -or -not ('KeyKeyWinNative.PendingFileOps' -as [type])) {\r\n" +
                    "  throw 'TsfHotSwapInterop.cs missing expected unified native interop types'\r\n" +
                    "}\r\n" +
                    "if ($env:LIB -ne $ExpectedLib) { throw \"Install Invoke-KeyKeyAddType did not restore LIB: '$env:LIB'\" }\r\n" +
                    ". (Import-SingleFunc $UninstallPs1 'Invoke-KeyKeyAddType')\r\n" +
                    "Invoke-KeyKeyAddType { Add-Type -TypeDefinition 'public class KeyKeyLibGuardUninstallCheck {}' }\r\n" +
                    "if (-not ('KeyKeyLibGuardUninstallCheck' -as [type])) { throw 'Uninstall Invoke-KeyKeyAddType failed' }\r\n" +
                    "if ($env:LIB -ne $ExpectedLib) { throw \"Uninstall Invoke-KeyKeyAddType did not restore LIB: '$env:LIB'\" }\r\n",
                    new UTF8Encoding(false));

                string libTestScript2 = Path.Combine(isolatedDir, "verify_lib_guard_pending_fallback.ps1");
                File.WriteAllText(
                    libTestScript2,
                    "param([string]$UninstallPs1, [string]$ExpectedLib)\r\n" +
                    "$ErrorActionPreference = 'Stop'\r\n" +
                    "if ($env:LIB -ne $ExpectedLib) { throw \"Expected poisoned LIB on entry; got '$env:LIB'\" }\r\n" +
                    "$t=$null; $e=$null\r\n" +
                    "$ast = [System.Management.Automation.Language.Parser]::ParseFile($UninstallPs1, [ref]$t, [ref]$e)\r\n" +
                    "if ($e -and $e.Count -gt 0) { throw \"Parse error in $UninstallPs1\" }\r\n" +
                    "$fn = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Initialize-KeyKeyPendingFileOps' }, $true)\r\n" +
                    "if ($null -eq $fn) { throw 'Missing Initialize-KeyKeyPendingFileOps' }\r\n" +
                    ". ([scriptblock]::Create($fn.Extent.Text))\r\n" +
                    "Initialize-KeyKeyPendingFileOps\r\n" +
                    "if (-not ('KeyKeyWinNative.PendingFileOps' -as [type])) { throw 'Standalone Initialize-KeyKeyPendingFileOps failed to compile PendingFileOps' }\r\n" +
                    "if ($env:LIB -ne $ExpectedLib) { throw \"Standalone Initialize-KeyKeyPendingFileOps did not restore LIB: '$env:LIB'\" }\r\n",
                    new UTF8Encoding(false));

                foreach (string[] runSpec in new[]
                {
                    new[] { "Invoke-KeyKeyAddType", "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + QuoteArg(libTestScript1) + " -InstallPs1 " + QuoteArg(installPs1) + " -UninstallPs1 " + QuoteArg(uninstallPs1) + " -InteropCs " + QuoteArg(interopCs) + " -ExpectedLib " + QuoteArg(poisonedLib) },
                    new[] { "Initialize-KeyKeyPendingFileOps", "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + QuoteArg(libTestScript2) + " -UninstallPs1 " + QuoteArg(uninstallPs1) + " -ExpectedLib " + QuoteArg(poisonedLib) }
                })
                {
                    var libPsi = new ProcessStartInfo
                    {
                        FileName = psExePath,
                        Arguments = runSpec[1],
                        UseShellExecute = false,
                        CreateNoWindow = true,
                        RedirectStandardOutput = true,
                        RedirectStandardError = true,
                        WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System)
                    };
                    libPsi.EnvironmentVariables["LIB"] = poisonedLib;
                    using (Process lp = Process.Start(libPsi))
                    {
                        if (lp == null) throw new Exception("Failed to launch poisoned-LIB regression test (" + runSpec[0] + ").");
                        Task<string> errT = lp.StandardError.ReadToEndAsync();
                        string outT = lp.StandardOutput.ReadToEnd();
                        lp.WaitForExit();
                        string errRes = errT.GetAwaiter().GetResult();
                        if (lp.ExitCode != 0)
                        {
                            string detail = !string.IsNullOrWhiteSpace(errRes) ? errRes.Trim() : (outT ?? "").Trim();
                            throw new Exception("Poisoned %LIB% CS1668 regression test (" + runSpec[0] + ") failed (rc=" + lp.ExitCode + "): " + detail);
                        }
                    }
                }

                Directory.Delete(isolatedDir, true);
                Console.WriteLine("KeyKeyUninstall self-test PASSED (3 locales x 6 DPI scales zero-clip layout, preserve-user-data default, CLI arg builder, targetAppData locale, Win32 QuoteArg, bounded self-cleanup, error sanitizer, MoveFileExW IntPtr.Zero contract, live mapped DLL + running EXE immediate quarantine removal, per-file Medium-IL reset, .cin symmetry, Explorer FileExts & cross-SID User Profile cleanup, poisoned %LIB% CS1668 guard).");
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
