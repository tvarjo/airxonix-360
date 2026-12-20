param(
    [string] $Xenia = 'D:\Games\xenia_canary_netplay_windows\xenia_canary_netplay.exe'
)

$ErrorActionPreference = 'Stop'
$emulator = Get-Item -LiteralPath $Xenia
$game = Get-Item -LiteralPath (Join-Path $PSScriptRoot 'build\airxonix.xex')
$config = Join-Path $game.DirectoryName 'airxonix-keyboard.config.toml'
if (!(Test-Path -LiteralPath $config)) {
    $existing = Join-Path $emulator.DirectoryName 'xenia-canary-netplay.config.toml'
    if (Test-Path -LiteralPath $existing) {
        Copy-Item -LiteralPath $existing -Destination $config
    } else {
        New-Item -ItemType File -Path $config | Out-Null
    }
}

$launchArgs = @(
    ('"{0}"' -f $game.FullName)
    ('--config="{0}"' -f $config)
    ('--storage_root="{0}"' -f $emulator.DirectoryName)
    '--hid=winkey'
    '--keyboard_mode=1'
    '--keyboard_user_index=0'
    '--keybind_right_thumb=0x78'
)
Start-Process -FilePath $emulator.FullName -ArgumentList $launchArgs -WorkingDirectory $emulator.DirectoryName
