# Builds Dual Box and gives the program its icon, which Blood can't do yet.
#   powershell -ExecutionPolicy Bypass -File build.ps1 [-Out dualbox.exe]
param([string]$Out = 'dualbox.exe')
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
blood build -o $Out
if ($LASTEXITCODE) { exit $LASTEXITCODE }

Add-Type @"
using System; using System.ComponentModel; using System.IO; using System.Runtime.InteropServices;
public static class ExeIcon {
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr BeginUpdateResourceW(string file, bool clear);
    [DllImport("kernel32", SetLastError = true)] static extern bool UpdateResourceW(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] data, int size);
    [DllImport("kernel32", SetLastError = true)] static extern bool EndUpdateResourceW(IntPtr h, bool discard);
    const ushort English = 1033;
    static void Check(bool ok) { if (!ok) throw new Win32Exception(); }
    public static void Set(string exe, string ico) {
        byte[] f = File.ReadAllBytes(ico);
        int n = BitConverter.ToUInt16(f, 4);
        // A program's icon list is the .ico file's, with image numbers in place of file offsets.
        var list = new MemoryStream();
        list.Write(f, 0, 6);
        IntPtr h = BeginUpdateResourceW(exe, false);
        Check(h != IntPtr.Zero);
        for (int i = 0; i < n; i++) {
            int at = 6 + 16 * i;
            byte[] image = new byte[BitConverter.ToInt32(f, at + 8)];
            Array.Copy(f, BitConverter.ToInt32(f, at + 12), image, 0, image.Length);
            Check(UpdateResourceW(h, (IntPtr)3, (IntPtr)(i + 1), English, image, image.Length));
            list.Write(f, at, 12);
            list.Write(BitConverter.GetBytes((ushort)(i + 1)), 0, 2);
        }
        byte[] g = list.ToArray();
        Check(UpdateResourceW(h, (IntPtr)14, (IntPtr)1, English, g, g.Length));
        Check(EndUpdateResourceW(h, false));
    }
}
"@
[ExeIcon]::Set((Resolve-Path $Out).Path, (Resolve-Path 'app.ico').Path)
"icon added to $Out"