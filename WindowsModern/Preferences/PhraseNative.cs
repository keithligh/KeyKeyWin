using System;
using System.Runtime.InteropServices;
using System.Text;

namespace KeyKeyPreferences
{
    public static class PhraseNative
    {
        private const string DllName = "KeyKeyPhraseHelper.dll";

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_GetCount(string userDbPath);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_GetRow(
            string userDbPath,
            int rowIndex,
            StringBuilder phraseOut,
            int phraseCap,
            StringBuilder readingOut,
            int readingCap);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_GetReadingsForChar(
            string systemDbPath,
            string singleChar,
            StringBuilder readingsOut,
            int readingsCap);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_AddOrUpdate(
            string userDbPath,
            string phrase,
            string bpmfReading);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_DeleteRow(
            string userDbPath,
            int rowIndex);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_DeletePhrase(
            string userDbPath,
            string phrase,
            string bpmfReading);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_ImportFile(
            string userDbPath,
            string filePath);

        [DllImport(DllName, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode)]
        public static extern int KeyKeyPhrase_ExportFile(
            string userDbPath,
            string filePath);

        public static string[] LookupReadingsForChar(string systemDbPath, string singleChar)
        {
            var sb = new StringBuilder(512);
            if (KeyKeyPhrase_GetReadingsForChar(systemDbPath, singleChar, sb, sb.Capacity) != 0 && sb.Length > 0)
            {
                return sb.ToString().Split(new[] { '|' }, StringSplitOptions.RemoveEmptyEntries);
            }
            return new string[0];
        }
    }
}
