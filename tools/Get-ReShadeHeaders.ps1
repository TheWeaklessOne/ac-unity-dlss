# Downloads the ReShade add-on API headers (crosire/reshade, include/) used to build the add-ons.
param([Parameter(Mandatory)][string]$Destination, [string]$Tag = 'v6.8.0')
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
New-Item -ItemType Directory -Force -Path $Destination | Out-Null
$list = Invoke-RestMethod "https://api.github.com/repos/crosire/reshade/contents/include?ref=$Tag" -UseBasicParsing
foreach ($f in $list | Where-Object { $_.name -like '*.hpp' }) {
    Invoke-WebRequest $f.download_url -OutFile (Join-Path $Destination $f.name) -UseBasicParsing
}
"ReShade headers ($Tag): $(@($list).Count) files in $Destination"
