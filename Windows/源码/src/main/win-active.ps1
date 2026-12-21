# 剪影 Windows 版：获取屏幕最上层可见窗口的矩形（物理像素，主屏左上角为原点）。
# 用法：powershell -NoProfile -ExecutionPolicy Bypass -File win-active.ps1 <自身PID>
param([int]$SelfPid = 0)

$ErrorActionPreference = 'SilentlyContinue'

Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public class JyWinEnum {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr hWnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder sb, int max);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextLength(IntPtr hWnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr hWnd, StringBuilder sb, int max);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr hWnd, int idx);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hWnd, int attr, out RECT r, int size);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hWnd, int attr, out int val, int size);

    static readonly HashSet<string> SkipClasses = new HashSet<string>(new string[] {
        "Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd",
        "Windows.UI.Core.CoreWindow", "ForegroundStaging", "MultitaskingViewFrame",
        "TaskListThumbnailWnd", "XamlExplorerHostIslandWindow", "DV2ControlHost"
    });

    public static string FindTopWindow(int selfPid) {
        // 优先 Per-Monitor V2，保证混合 DPI 多屏下坐标也是真实物理像素
        try { SetProcessDpiAwarenessContext(new IntPtr(-4)); } catch (Exception) { }
        SetProcessDPIAware();
        string result = null;
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            if (result != null) return false;
            if (!IsWindowVisible(h) || IsIconic(h)) return true;
            int len = GetWindowTextLength(h);
            if (len <= 0) return true;
            StringBuilder cls = new StringBuilder(256);
            GetClassName(h, cls, cls.Capacity);
            string c = cls.ToString();
            if (SkipClasses.Contains(c)) return true;
            uint pid = 0;
            GetWindowThreadProcessId(h, out pid);
            if (selfPid > 0 && (int)pid == selfPid) return true;
            // 跳过工具窗口（输入法候选、托盘浮窗等）
            int ex = GetWindowLong(h, -20);
            if ((ex & 0x00000080) != 0) return true;
            int cloaked = 0;
            if (DwmGetWindowAttribute(h, 14, out cloaked, sizeof(int)) == 0 && cloaked != 0) return true;
            RECT r;
            if (DwmGetWindowAttribute(h, 9, out r, Marshal.SizeOf(typeof(RECT))) != 0) {
                if (!GetWindowRect(h, out r)) return true;
            }
            int w = r.Right - r.Left, hh = r.Bottom - r.Top;
            if (w < 40 || hh < 40) return true;
            StringBuilder title = new StringBuilder(512);
            GetWindowText(h, title, title.Capacity);
            string t = title.ToString().Trim();
            if (t.Length == 0) return true;
            result = "{\"x\":" + r.Left + ",\"y\":" + r.Top + ",\"width\":" + w + ",\"height\":" + hh + "}";
            return false;
        }, IntPtr.Zero);
        return result;
    }
}
"@

$out = [JyWinEnum]::FindTopWindow($SelfPid)
if ($out) { Write-Output $out } else { Write-Output '{}' }
