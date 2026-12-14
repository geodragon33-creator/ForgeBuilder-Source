param(
  [Parameter(Mandatory=$true)][ValidateSet('Preview','Zip')][string]$Mode,
  [Parameter(Mandatory=$true)][string]$Project,
  [Parameter(Mandatory=$true)][string]$Result,
  [string]$Choice,
  [string]$Name='ForgeApp'
)
$ErrorActionPreference='Stop'
$utf8=New-Object System.Text.UTF8Encoding($false)
$engine=Split-Path -Parent $PSScriptRoot
$forge=Join-Path $engine 'bin\forge.exe'
$work=$null
$pending=$null
function Save-Result($record) {
  [IO.File]::WriteAllText($Result,($record | ConvertTo-Json -Depth 8 -Compress),$utf8)
}
function Read-Project([string]$root) {
  $found=[System.Collections.Generic.List[object]]::new()
  $dirs=[System.Collections.Generic.Stack[string]]::new()
  $dirs.Push($root)
  $prefix=$root.TrimEnd('\')+'\'
  $seen=0
  while ($dirs.Count) {
    if ((++$seen) -gt 4000) { throw 'Too many folders for export review. Try a smaller project folder.' }
    foreach ($item in (Get-ChildItem -LiteralPath ($dirs.Pop()) -Force)) {
      if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
      if ($item.Name.StartsWith('.') -or ($item.Attributes -band [IO.FileAttributes]::Hidden)) { continue }
      if ($item.PSIsContainer) {
        if ($item.Name -notin @('dist','export','exports','build','backups','node_modules','__pycache__')) { $dirs.Push($item.FullName) }
        continue
      }
      if ($item.Extension -in @('.pem','.pfx','.p12','.key','.log','.bak','.tmp') -or $item.Name -in @('credentials.json','secrets.json','Thumbs.db','desktop.ini','id_rsa','id_ed25519')) { continue }
      if ($found.Count -ge 12000) { throw 'Too many files for export review. Try a smaller project folder.' }
      $suggest=$item.Name -notmatch '^(README|AI_GUIDE|PLAN|PROGRESS|TODO|(?:.*[-_ ])?notes)(?:[._ -]|$)'
      $found.Add(@{ path=$item.FullName.Substring($prefix.Length); size=$item.Length; stamp=$item.LastWriteTimeUtc.ToFileTimeUtc().ToString(); include=$suggest })
    }
  }
  return ,@($found.ToArray() | Sort-Object { $_.path })
}
try {
  $root=(Resolve-Path -LiteralPath $Project).ProviderPath
  if (!(Test-Path -LiteralPath (Join-Path $root 'project.lua') -PathType Leaf)) { throw 'The folder does not have a project.lua file.' }
  $manifest=Read-Project $root
  if ($Mode -eq 'Preview') {
    Save-Result @{ ok=$true; files=$manifest }
  } else {
    if (!$Choice) { throw 'No reviewed file selection was provided.' }
    $review=ConvertFrom-Json -InputObject ([IO.File]::ReadAllText($Choice))
    $available=@{}
    foreach ($f in $manifest) { $available[$f.path]=$f }
    $chosen=@($review.files)
    if ($chosen.Count -eq 0 -or !($chosen.path -contains 'project.lua')) { throw 'Select project.lua and the files your project needs.' }
    $temp=(Resolve-Path -LiteralPath $env:TEMP).ProviderPath.TrimEnd('\')
    $work=Join-Path $temp ('ForgeZip-'+[guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    $inputDir=Join-Path $work 'Source'
    New-Item -ItemType Directory -Path $inputDir | Out-Null
    foreach ($picked in $chosen) {
      $f=$available[[string]$picked.path]
      if (!$f -or $f.stamp -ne [string]$picked.stamp -or $f.size -ne $picked.size) { throw "A selected file changed or is unavailable: $($picked.path). Refresh the preview before exporting." }
      $src=Join-Path $root $f.path
      $dst=Join-Path $inputDir $f.path
      New-Item -ItemType Directory -Path (Split-Path -Parent $dst) -Force | Out-Null
      Copy-Item -LiteralPath $src -Destination $dst
      $after=Get-Item -LiteralPath $src -Force
      if ($after.LastWriteTimeUtc.ToFileTimeUtc().ToString() -ne $f.stamp -or $after.Length -ne $f.size) { throw "File changed during export: $($f.path). Refresh the preview." }
    }
    $package=Join-Path $work 'Package'
    $previous=$ErrorActionPreference
    try {
      $ErrorActionPreference='Continue'
      $output=@(& $forge build $inputDir --out $package 2>&1 | ForEach-Object { $_.ToString() })
      $code=$LASTEXITCODE
    } finally { $ErrorActionPreference=$previous }
    if ($code -ne 0) { throw ("Build could not finish:" + [Environment]::NewLine + ($output -join [Environment]::NewLine)) }
    foreach ($nameToCopy in @('licenses','LICENSE')) {
      $notice=Join-Path $engine $nameToCopy
      if (Test-Path -LiteralPath $notice) { Copy-Item -LiteralPath $notice -Destination $package -Recurse }
    }
    [IO.File]::WriteAllText((Join-Path $package 'START-HERE.txt'),"Extract the entire ZIP to a writable folder. Open the .exe beside the runtime files; do not move it out of the folder by itself.",$utf8)
    $safe=($Name -replace '[^a-zA-Z0-9 _-]','').Trim()
    if (!$safe) { $safe='ForgeApp' }
    if ($safe.Length -gt 70) { $safe=$safe.Substring(0,70).Trim() }
    $dist=Join-Path $engine 'dist'
    New-Item -ItemType Directory -Path $dist -Force | Out-Null
    $id=[guid]::NewGuid().ToString('N').Substring(0,8)
    $target=Join-Path $dist "$safe-Windows-x64-$(Get-Date -Format 'yyyyMMdd-HHmmss')-$id.zip"
    $pending="$target.partial"
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::CreateFromDirectory($package,$pending,[IO.Compression.CompressionLevel]::Optimal,$false)
    Move-Item -LiteralPath $pending -Destination $target
    Save-Result @{ ok=$true; zip=$target }
  }
} catch {
  Save-Result @{ ok=$false; error=$_.Exception.Message }
  exit 1
} finally {
  if ($pending -and (Test-Path -LiteralPath $pending -PathType Leaf)) { Remove-Item -LiteralPath $pending -Force }
  if ($work -and (Test-Path -LiteralPath $work -PathType Container)) {
    $actual=(Resolve-Path -LiteralPath $work).ProviderPath
    if ($actual -eq $work -and (Split-Path -Parent $actual) -eq $temp -and (Split-Path -Leaf $actual) -match '^ForgeZip-[a-f0-9]{32}$') {
      Remove-Item -LiteralPath $actual -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
}
