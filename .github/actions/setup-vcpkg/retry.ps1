# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Runs a command that fails now and then up to four times.
function Invoke-WithRetry([string] $what, [scriptblock] $command) {
  foreach ($delay in 10, 30, 60, 0) {
    & $command
    if ($LASTEXITCODE -eq 0) { return }
    if ($delay -ne 0) {
      Write-Host "$what failed, next attempt in $delay seconds"
      Start-Sleep -Seconds $delay
    }
  }
  throw "$what failed"
}
