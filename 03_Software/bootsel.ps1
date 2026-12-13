# Puts the running RP2040 DAC into BOOTSEL (flash) mode - no button needed.
# Sends the HID output report "BOOTSEL!" to the DAC's debug interface
# (VID cafe / PID 4dae). The DAC then appears as drive "RPI-RP2".
# Usage:  bootsel.ps1          (exit code 0 = command sent)
$ErrorActionPreference = 'Stop'

if (-not ('DacHid' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

public static class DacHid {
    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVICE_INTERFACE_DATA { public int cbSize; public Guid InterfaceClassGuid; public int Flags; public IntPtr Reserved; }

    [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid g);
    [DllImport("hid.dll", SetLastError = true)] static extern bool HidD_SetOutputReport(SafeFileHandle h, byte[] buf, int len);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr SetupDiGetClassDevs(ref Guid g, IntPtr enumerator, IntPtr hwnd, int flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr set, IntPtr devInfo, ref Guid g, int idx, ref SP_DEVICE_INTERFACE_DATA d);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInterfaceDetail(IntPtr set, ref SP_DEVICE_INTERFACE_DATA d, IntPtr detail, int size, out int req, IntPtr devInfo);
    [DllImport("setupapi.dll")] static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);

    // Returns: 0 = sent, 1 = device not found, 2 = send failed
    public static int SendBootsel(string match) {
        Guid g; HidD_GetHidGuid(out g);
        IntPtr set = SetupDiGetClassDevs(ref g, IntPtr.Zero, IntPtr.Zero, 0x12); // PRESENT | DEVICEINTERFACE
        bool found = false;
        try {
            for (int i = 0; ; i++) {
                var d = new SP_DEVICE_INTERFACE_DATA(); d.cbSize = Marshal.SizeOf(d);
                if (!SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref g, i, ref d)) break;
                int req;
                SetupDiGetDeviceInterfaceDetail(set, ref d, IntPtr.Zero, 0, out req, IntPtr.Zero);
                IntPtr buf = Marshal.AllocHGlobal(req);
                string path;
                try {
                    Marshal.WriteInt32(buf, IntPtr.Size == 8 ? 8 : 6);
                    if (!SetupDiGetDeviceInterfaceDetail(set, ref d, buf, req, out req, IntPtr.Zero)) continue;
                    path = Marshal.PtrToStringUni(new IntPtr(buf.ToInt64() + 4));
                } finally { Marshal.FreeHGlobal(buf); }
                if (path.ToLowerInvariant().IndexOf(match) < 0) continue;
                found = true;
                // Access 0 is enough for HidD_SetOutputReport (works even if another app has it open)
                using (var h = CreateFile(path, 0, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
                    if (h.IsInvalid) continue;
                    byte[] rep = new byte[9];             // report ID 0 + 8 bytes
                    byte[] cmd = System.Text.Encoding.ASCII.GetBytes("BOOTSEL!");
                    Array.Copy(cmd, 0, rep, 1, 8);
                    if (HidD_SetOutputReport(h, rep, rep.Length)) return 0;
                }
            }
        } finally { SetupDiDestroyDeviceInfoList(set); }
        return found ? 2 : 1;
    }
}
'@
}

$r = [DacHid]::SendBootsel('vid_cafe&pid_4dae')
switch ($r) {
    0 { Write-Host "BOOTSEL command sent - DAC is rebooting as drive RPI-RP2."; exit 0 }
    1 { Write-Host "DAC not found (is the DAC firmware running and USB plugged in?)"; exit 1 }
    default { Write-Host "DAC found, but sending failed."; exit 2 }
}
