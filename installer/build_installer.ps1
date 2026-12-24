param(
  [switch]$RebuildZip,
  [string]$ZipPath = "C:\Users\Admin\Documents\Codex\2026-12-20\se\outputs\Alpines2k8Recomp-Windows.zip",
  [string]$OutputExe = "C:\Users\Admin\Documents\Codex\2026-12-20\se\outputs\Alpines2k8RecompSetup.exe"
)

$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$releaseRoot = Split-Path -Parent $scriptDir
$icoPath = Join-Path $releaseRoot "resources\apf2k8.ico"

function Embed-ExeIcon {
  param(
    [Parameter(Mandatory)][string]$ExePath,
    [Parameter(Mandatory)][string]$IconPath
  )
  if (-not ("Win32IconEmbedder" -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;

public static class Win32IconEmbedder
{
    private static readonly IntPtr RT_ICON = new IntPtr(3);
    private static readonly IntPtr RT_GROUP_ICON = new IntPtr(14);
    private const ushort LANG_US_ENGLISH = 1033;

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr BeginUpdateResourceW(string pFileName, bool bDeleteExistingResources);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool UpdateResourceW(IntPtr hUpdate, IntPtr lpType, IntPtr lpName, ushort wLanguage, byte[] lpData, uint cbData);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool EndUpdateResourceW(IntPtr hUpdate, bool fDiscard);

    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    public static extern int ExtractIconExW(string lpszFile, int nIconIndex, IntPtr[] phiconLarge, IntPtr[] phiconSmall, int nIcons);

    public static int Embed(string exePath, string icoPath)
    {
        byte[] ico = File.ReadAllBytes(icoPath);
        if (ico.Length < 6)
            throw new InvalidDataException("Icon file is too small.");

        ushort reserved = BitConverter.ToUInt16(ico, 0);
        ushort type = BitConverter.ToUInt16(ico, 2);
        ushort count = BitConverter.ToUInt16(ico, 4);
        if (reserved != 0 || type != 1 || count == 0)
            throw new InvalidDataException("Invalid ICO header.");

        if (ico.Length < 6 + count * 16)
            throw new InvalidDataException("Truncated ICO directory.");

        byte[] groupData = new byte[6 + count * 14];
        Buffer.BlockCopy(ico, 0, groupData, 0, 6);

        IntPtr hUpdate = BeginUpdateResourceW(exePath, false);
        if (hUpdate == IntPtr.Zero)
            throw new Win32Exception(Marshal.GetLastWin32Error(), "BeginUpdateResourceW failed.");

        bool committed = false;
        try
        {
            for (int i = 0; i < count; i++)
            {
                int entryOff = 6 + i * 16;
                uint bytesInRes = BitConverter.ToUInt32(ico, entryOff + 8);
                uint imageOff = BitConverter.ToUInt32(ico, entryOff + 12);
                if (imageOff + bytesInRes > (uint)ico.Length)
                    throw new InvalidDataException("ICO entry extends past EOF.");

                byte[] frame = new byte[bytesInRes];
                Buffer.BlockCopy(ico, (int)imageOff, frame, 0, (int)bytesInRes);

                ushort iconId = (ushort)(i + 1);
                if (!UpdateResourceW(hUpdate, RT_ICON, new IntPtr(iconId), LANG_US_ENGLISH, frame, bytesInRes))
                    throw new Win32Exception(Marshal.GetLastWin32Error(), "UpdateResourceW(RT_ICON) failed.");

                int grpEntryOff = 6 + i * 14;
                Buffer.BlockCopy(ico, entryOff, groupData, grpEntryOff, 12);
                byte[] idBytes = BitConverter.GetBytes(iconId);
                groupData[grpEntryOff + 12] = idBytes[0];
                groupData[grpEntryOff + 13] = idBytes[1];
            }

            if (!UpdateResourceW(hUpdate, RT_GROUP_ICON, new IntPtr(1), LANG_US_ENGLISH, groupData, (uint)groupData.Length))
                throw new Win32Exception(Marshal.GetLastWin32Error(), "UpdateResourceW(RT_GROUP_ICON) failed.");

            if (!EndUpdateResourceW(hUpdate, false))
                throw new Win32Exception(Marshal.GetLastWin32Error(), "EndUpdateResourceW failed.");
            committed = true;
        }
        finally
        {
            if (!committed)
                EndUpdateResourceW(hUpdate, true);
        }

        return ExtractIconExW(exePath, -1, null, null, 0);
    }
}
"@
  }
  $iconCount = [Win32IconEmbedder]::Embed($ExePath, $IconPath)
  if ($iconCount -lt 1) {
    throw "Icon embedding verification failed for $ExePath (ExtractIconExW returned $iconCount)"
  }
  Write-Host "Embedded icon into staged executable ($iconCount icon group(s)): $ExePath"
}

if ($RebuildZip) {
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  $buildDir = Join-Path (Split-Path -Parent $releaseRoot) "APF2K8-PC\build"
  if (-not (Test-Path -LiteralPath (Join-Path $buildDir "apf2k8.exe"))) {
    throw "Missing build artifact: $buildDir\apf2k8.exe"
  }
  $stage = Join-Path $env:TEMP ("alpines2k8-stage-" + [Guid]::NewGuid().ToString("N"))
  New-Item -ItemType Directory -Path "$stage\run" -Force | Out-Null
  New-Item -ItemType Directory -Path "$stage\scripts" -Force | Out-Null
  try {
    Copy-Item -LiteralPath "$buildDir\apf2k8.exe" -Destination $stage -Force
    if (Test-Path -LiteralPath $icoPath) {
      Embed-ExeIcon -ExePath (Join-Path $stage "apf2k8.exe") -IconPath $icoPath
    } else {
      Write-Warning "Icon not found at $icoPath; packaging apf2k8.exe without embedded icon."
    }
    Get-ChildItem -LiteralPath $buildDir -Filter "*.dll" | Copy-Item -Destination $stage -Force
    foreach ($rf in @("recomplauncher.json", "LICENSE", "THIRD_PARTY_LICENSES.md", "README.md")) {
      Copy-Item -LiteralPath (Join-Path $releaseRoot $rf) -Destination $stage -Force
    }
    Copy-Item -LiteralPath (Join-Path $releaseRoot "run\gamecontrollerdb.txt") -Destination "$stage\run\" -Force
    Copy-Item -LiteralPath (Join-Path $releaseRoot "scripts\play.cmd") -Destination "$stage\scripts\" -Force
    Copy-Item -LiteralPath (Join-Path $releaseRoot "scripts\play-1080p.cmd") -Destination "$stage\scripts\" -Force
    $rovScript = Join-Path $releaseRoot "scripts\play-1080p-rov.cmd"
    if (Test-Path -LiteralPath $rovScript) {
      Copy-Item -LiteralPath $rovScript -Destination "$stage\scripts\" -Force
    }
    if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
    [System.IO.Compression.ZipFile]::CreateFromDirectory($stage, $ZipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)
  } finally {
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
  }
}

if (-not (Test-Path -LiteralPath $ZipPath)) {
  throw "Payload zip not found: $ZipPath"
}

$csproj = Join-Path $scriptDir "Alpines2k8RecompSetup.csproj"
& dotnet build $csproj -c Release --nologo --no-incremental `
  -p:EnableSourceControlManagerQueries=false `
  -p:EnableSourceLink=false `
  "-p:PayloadArchive=$ZipPath"

if ($LASTEXITCODE -ne 0) {
  throw "Installer build failed with exit code $LASTEXITCODE"
}

$builtExe = Join-Path $scriptDir "bin\Release\net48\Alpines2k8RecompSetup.exe"
if (-not (Test-Path -LiteralPath $builtExe)) {
  throw "Expected installer executable not found: $builtExe"
}

Copy-Item -LiteralPath $builtExe -Destination $OutputExe -Force
$item = Get-Item -LiteralPath $OutputExe
$hash = (Get-FileHash -LiteralPath $OutputExe -Algorithm SHA256).Hash
$mb = "{0:N1} MB" -f ($item.Length / 1MB)
Write-Host "Built: $OutputExe ($mb, $($item.Length) bytes)"
Write-Host "SHA-256: $hash"
