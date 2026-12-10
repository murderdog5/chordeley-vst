# Chordeley のインストール（install.bat から呼ばれる）
#  1. Chordeley.vst3          → C:\Program Files\Common Files\VST3\
#  2. Chordeley.package       → C:\Program Files\PreSonus\Studio One *\Scripts\
#  3. Chordeley Link（外部デバイス）→ %APPDATA%\PreSonus\Studio One *\User Devices\Chordeley Link\
#  4. 受け渡し用フォルダ        → C:\Users\Public\Chordeley\mailbox\
param([string]$UserAppData = $env:APPDATA)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

# 管理者でなければ、管理者として開き直す（Program Files に書くため）
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Start-Process powershell -Verb RunAs -ArgumentList @(
        "-NoProfile", "-ExecutionPolicy", "Bypass",
        "-File", "`"$($MyInvocation.MyCommand.Path)`"",
        "-UserAppData", "`"$UserAppData`"")
    exit
}

function Done([string]$message) {
    Write-Host ""
    Write-Host $message
    Read-Host "Enter キーで閉じます"
    exit
}

try {
    if (Get-Process -Name "Studio One" -ErrorAction SilentlyContinue) {
        Done "Studio One が起動しています。終了してから、もう一度 install.bat を実行してください。"
    }

    # 1. VST3
    $vst3 = Join-Path $here "Chordeley.vst3"
    $vst3Dir = Join-Path ${env:CommonProgramFiles} "VST3"
    New-Item -ItemType Directory -Force -Path $vst3Dir | Out-Null
    Remove-Item -Recurse -Force (Join-Path $vst3Dir "Chordeley.vst3") -ErrorAction SilentlyContinue
    Copy-Item -Recurse -Force $vst3 $vst3Dir
    Write-Host "[1/4] VST3        → $vst3Dir"

    # 2. 編集コマンド（Studio One 本体のフォルダ）
    $apps = @(Get-ChildItem "C:\Program Files\PreSonus" -Directory -Filter "Studio One*" -ErrorAction SilentlyContinue)
    if ($apps.Count -eq 0) { Done "C:\Program Files\PreSonus に Studio One が見つかりません。" }
    foreach ($app in $apps) {
        $scripts = Join-Path $app.FullName "Scripts"
        New-Item -ItemType Directory -Force -Path $scripts | Out-Null
        Copy-Item -Force (Join-Path $here "Chordeley.package") $scripts
        Write-Host "[2/4] 編集コマンド → $scripts"
    }

    # 3. 外部デバイス（ユーザーごとの設定フォルダ）
    $profiles = @(Get-ChildItem (Join-Path $UserAppData "PreSonus") -Directory -Filter "Studio One*" -ErrorAction SilentlyContinue)
    if ($profiles.Count -eq 0) { Done "$UserAppData\PreSonus に Studio One の設定フォルダが見つかりません。一度 Studio One を起動してから実行してください。" }
    foreach ($p in $profiles) {
        $target = Join-Path $p.FullName "User Devices\Chordeley Link"
        New-Item -ItemType Directory -Force -Path $target | Out-Null
        Copy-Item -Force (Join-Path $here "Chordeley Link\*") $target
        Write-Host "[3/4] 外部デバイス → $target"
    }

    # 4. 受け渡し用フォルダ（Studio One とプラグインの両方が読み書きする）
    $mailbox = "C:\Users\Public\Chordeley\mailbox"
    New-Item -ItemType Directory -Force -Path $mailbox | Out-Null
    Write-Host "[4/4] 受け渡し用   → $mailbox"

    Done "完了しました。loopMIDI に「Chordeley」ポートを作り、Studio One で外部デバイス「Chordeley Link」を追加してください（README 参照）。"
}
catch {
    Done ("失敗しました：" + $_.Exception.Message)
}
