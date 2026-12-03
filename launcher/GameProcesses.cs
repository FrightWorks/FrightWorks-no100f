using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace FrightWorks;

static class GameProcesses
{
    [StructLayout(LayoutKind.Sequential)]
    struct UnicodeString
    {
        public ushort Length;
        public ushort MaximumLength;
        public IntPtr Buffer;
    }

    [DllImport("ntdll.dll")]
    static extern int NtQueryInformationProcess(IntPtr process, int infoClass, IntPtr info, int size, out int returned);
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr CommandLineToArgvW(string commandLine, out int argc);
    [DllImport("kernel32.dll")]
    static extern IntPtr LocalFree(IntPtr memory);

    static bool IsGenerator(Process process)
    {
        if (OperatingSystem.IsLinux())
        {
            var bytes = File.ReadAllBytes($"/proc/{process.Id}/cmdline");
            var command = Encoding.UTF8.GetString(bytes);
            if (command.EndsWith('\0')) command = command[..^1];
            var args = command.Split('\0');
            return args.Length == 4 && args[1] == "--achievement-icons";
        }
        if (!OperatingSystem.IsWindows()) return false;
        const int commandLineInformation = 60;
        NtQueryInformationProcess(process.Handle, commandLineInformation, IntPtr.Zero, 0, out int size);
        if (size < Marshal.SizeOf<UnicodeString>() || size > 1024 * 1024) return false;
        IntPtr data = Marshal.AllocHGlobal(size);
        try
        {
            if (NtQueryInformationProcess(process.Handle, commandLineInformation, data, size, out _) != 0) return false;
            var text = Marshal.PtrToStructure<UnicodeString>(data);
            long start = data.ToInt64(), pointer = text.Buffer.ToInt64();
            if ((text.Length & 1) != 0 || pointer < start || pointer > start + size ||
                text.Length > start + size - pointer) return false;
            string? commandLine = Marshal.PtrToStringUni(text.Buffer, text.Length / 2);
            if (string.IsNullOrEmpty(commandLine)) return false;
            var argv = CommandLineToArgvW(commandLine, out int argc);
            if (argv == IntPtr.Zero) return false;
            try
            {
                return argc == 4 && Marshal.PtrToStringUni(Marshal.ReadIntPtr(argv, IntPtr.Size)) == "--achievement-icons";
            }
            finally { LocalFree(argv); }
        }
        finally { Marshal.FreeHGlobal(data); }
    }

    // Unknown or inaccessible processes are treated as games, as before.
    internal static bool IsGameProcess(Process process, string exe)
    {
        try
        {
            string? path = OperatingSystem.IsLinux()
                ? File.ResolveLinkTarget($"/proc/{process.Id}/exe", false)?.FullName
                : process.MainModule?.FileName;
            if (!string.Equals(path, exe, OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
                return false;
            try { return !IsGenerator(process); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or
                                       System.ComponentModel.Win32Exception or NotSupportedException)
            {
                return true;
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or
                                   System.ComponentModel.Win32Exception or NotSupportedException)
        {
            return !OperatingSystem.IsLinux();
        }
    }
}
