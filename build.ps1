$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE) { throw 'Configure failed' }
cmake --build build --config Release --target ReadingLens checks
if ($LASTEXITCODE) { throw 'Build failed' }
& .\build\Release\checks.exe
if ($LASTEXITCODE) { throw 'Checks failed' }
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item .\build\Release\*.exe -Exclude checks.exe -Destination dist
Copy-Item *.txt,*.html -Exclude CMakeLists.txt -Destination dist
Compress-Archive -Path dist\* -DestinationPath ReadingLens-x64.zip -Force
