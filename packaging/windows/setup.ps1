# One-time setup of a Windows machine (or VM) for building the Windows package, run in an
# administrator PowerShell: Python (for CMake, Ninja and Qt's installer) and Visual Studio 2022's
# C++ Build Tools. Then turn on Settings > System > Optional features > OpenSSH Server, and add
# your public key (C:\ProgramData\ssh\administrators_authorized_keys for an administrator account).
$ErrorActionPreference = 'Stop'
winget install --id Python.Python.3.12 --exact --silent --accept-package-agreements --accept-source-agreements
winget install --id Microsoft.VisualStudio.2022.BuildTools --exact --silent --accept-package-agreements `
  --accept-source-agreements --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
Write-Output "Done. Open a new shell (so PATH picks up Python) before building."
