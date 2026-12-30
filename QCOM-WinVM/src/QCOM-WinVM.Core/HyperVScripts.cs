// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

namespace QCOM_WinVM.Core;

/// <summary>
/// Generates the PowerShell scripts that drive the Hyper-V module. Kept free of process
/// execution.
/// </summary>
public static class HyperVScripts
{
    public const string JsonMarker = "##JSON##";

    /// <summary>Common prologue/epilogue: strict errors, no prompts, UTF-8, JSON output marker.</summary>
    public static string Wrap(string body) => $$$"""
        $ErrorActionPreference = 'Stop'
        $ProgressPreference = 'SilentlyContinue'
        $WarningPreference = 'SilentlyContinue'
        $ConfirmPreference = 'None'
        [Console]::OutputEncoding = [System.Text.Encoding]::UTF8
        function Out-Json($o) { [Console]::Out.WriteLine('{{{JsonMarker}}}' + (ConvertTo-Json -InputObject $o -Depth 6 -Compress)) }
        try {
        Import-Module Hyper-V -ErrorAction Stop
        {{{body}}}
        } catch {
            [Console]::Error.WriteLine($_.Exception.Message)
            exit 1
        }
        exit 0
        """;

    private static string GetVm(Guid id) =>
        $"$vm = Get-VM -Id {Ps.Q(id)}\n";

    private static string GetSnapshot(Guid snapshotId) => $$$"""
        $snap = Get-VMSnapshot -VM $vm | Where-Object { $_.Id -eq [guid]{{{Ps.Q(snapshotId)}}} } | Select-Object -First 1
        if (-not $snap) { throw {{{Ps.Q(Loc.T("ps.snapNotFound"))}}} }

        """;

    public static string HostInfo() => Wrap("""
        $h = Get-VMHost
        $os = Get-CimInstance Win32_OperatingSystem
        $sw = @(Get-VMSwitch | Sort-Object Name | ForEach-Object { [pscustomobject]@{ Name = $_.Name; SwitchType = $_.SwitchType.ToString() } })
        Out-Json ([pscustomobject]@{
            ComputerName = $h.ComputerName
            OsCaption = $os.Caption
            Arch = $env:PROCESSOR_ARCHITECTURE
            LogicalProcessorCount = [int]$h.LogicalProcessorCount
            MemoryCapacityMB = [int64]($h.MemoryCapacity / 1MB)
            VirtualMachinePath = $h.VirtualMachinePath
            VirtualHardDiskPath = $h.VirtualHardDiskPath
            Switches = $sw
        })
        """);

    public static string ListVms() => Wrap("""
        $list = @(Get-VM | Sort-Object Name | ForEach-Object {
            [pscustomobject]@{
                Id = $_.VMId.ToString()
                Name = $_.Name
                State = $_.State.ToString()
                CpuUsage = [int]$_.CPUUsage
                MemoryAssignedMB = [int64]($_.MemoryAssigned / 1MB)
                MemoryStartupMB = [int64]($_.MemoryStartup / 1MB)
                ProcessorCount = [int]$_.ProcessorCount
                Uptime = $_.Uptime.ToString('d\.hh\:mm\:ss')
            }
        })
        Out-Json $list
        """);

    public static string VmDetails(Guid id) => Wrap(GetVm(id) + """
        $fw = Get-VMFirmware -VM $vm
        $mem = Get-VMMemory -VM $vm
        $tpm = $false
        try { $tpm = [bool](Get-VMSecurity -VM $vm).TpmEnabled } catch { $tpm = $false }
        $disks = @(Get-VMHardDiskDrive -VM $vm | ForEach-Object {
            [pscustomobject]@{ Path = $_.Path; ControllerType = $_.ControllerType.ToString(); ControllerNumber = [int]$_.ControllerNumber; ControllerLocation = [int]$_.ControllerLocation }
        })
        $dvds = @(Get-VMDvdDrive -VM $vm | ForEach-Object {
            [pscustomobject]@{ Path = $_.Path; ControllerNumber = [int]$_.ControllerNumber; ControllerLocation = [int]$_.ControllerLocation }
        })
        $nics = @(Get-VMNetworkAdapter -VM $vm | ForEach-Object {
            [pscustomobject]@{ Name = $_.Name; SwitchName = $_.SwitchName; MacAddress = $_.MacAddress; IPAddresses = @($_.IPAddresses | ForEach-Object { [string]$_ }) }
        })
        $snaps = @(Get-VMSnapshot -VM $vm | Sort-Object CreationTime | ForEach-Object {
            [pscustomobject]@{
                Id = $_.Id.ToString()
                Name = $_.Name
                CreationTime = $_.CreationTime.ToString('o')
                ParentSnapshotId = [string]$_.ParentSnapshotId
                SnapshotType = $_.SnapshotType.ToString()
            }
        })
        Out-Json ([pscustomobject]@{
            Id = $vm.VMId.ToString()
            Name = $vm.Name
            State = $vm.State.ToString()
            Status = [string]$vm.Status
            Generation = [int]$vm.Generation
            Version = [string]$vm.Version
            Path = $vm.Path
            Notes = $vm.Notes
            ProcessorCount = [int]$vm.ProcessorCount
            CpuUsage = [int]$vm.CPUUsage
            MemoryStartupMB = [int64]($vm.MemoryStartup / 1MB)
            MemoryAssignedMB = [int64]($vm.MemoryAssigned / 1MB)
            DynamicMemory = [bool]$mem.DynamicMemoryEnabled
            Uptime = $vm.Uptime.ToString('d\.hh\:mm\:ss')
            SecureBoot = [string]$fw.SecureBoot
            SecureBootTemplate = $fw.SecureBootTemplate
            TpmEnabled = $tpm
            CheckpointType = [string]$vm.CheckpointType
            ParentSnapshotId = [string]$vm.ParentSnapshotId
            Disks = $disks
            Dvds = $dvds
            Nics = $nics
            Snapshots = $snaps
        })
        """);

    // ---------- power ----------

    /// <summary>VHDX files below this size are treated as "nothing installed yet".</summary>
    public const long EmptyDiskThresholdBytes = 1L << 30;

    /// <summary>
    /// Starts (or resumes) the VM. With <paramref name="autoBootFromDvd"/>, when the VM is cold-booting
    /// from a DVD with an ISO and its first disk is still empty, it types Space on the virtual keyboard
    /// for <paramref name="pressSeconds"/> seconds. Windows media shows "Press any key to boot from CD or DVD"
    /// for only a few seconds and fails over to the next boot device if nobody answers.
    /// </summary>
    public static string Start(Guid id, bool autoBootFromDvd = false, int pressSeconds = 15) => Wrap(GetVm(id) + $$$"""
        $result = [pscustomobject]@{ KeysSent = 0; Reason = '' }
        if ($vm.State -eq 'Paused') {
            Resume-VM -VM $vm
            $result.Reason = 'resumed'
            Out-Json $result
            return
        }
        $coldBoot = $vm.State -eq 'Off'
        $press = $false
        if ({{{Ps.B(autoBootFromDvd)}}} -and $coldBoot) {
            $first = @((Get-VMFirmware -VM $vm).BootOrder)[0]
            $dev = if ($first) { $first.Device } else { $null }
            if (-not ($dev -and $dev.GetType().Name -eq 'DvdDrive' -and $dev.Path)) {
                $result.Reason = 'first boot device is not a DVD with media'
            } else {
                $disk = Get-VMHardDiskDrive -VM $vm | Select-Object -First 1
                $size = 0
                if ($disk -and $disk.Path) { $size = $(try { [int64](Get-VHD -Path $disk.Path).FileSize } catch { [int64]::MaxValue }) }
                if ($size -ge {{{Ps.N(EmptyDiskThresholdBytes)}}}) { $result.Reason = 'disk already has data' }
                else { $press = $true }
            }
        } elseif (-not $coldBoot) {
            $result.Reason = 'not a cold boot'
        }
        Start-VM -VM $vm
        if ($press) {
        {{{PressSpaceLoop(pressSeconds)}}}
        }
        Out-Json $result
        """);

    /// <summary>Types Space on the VM's virtual keyboard repeatedly; expects $vm and $result in scope.</summary>
    private static string PressSpaceLoop(int seconds) => $$$"""
            $filter = "Name='" + $vm.VMId.ToString() + "'"
            $deadline = (Get-Date).AddSeconds({{{Ps.N(seconds)}}})
            $kb = $null
            while ((Get-Date) -lt $deadline) {
                try {
                    if (-not $kb) {
                        $cs = Get-CimInstance -Namespace root\virtualization\v2 -ClassName Msvm_ComputerSystem -Filter $filter
                        $kb = Get-CimAssociatedInstance -InputObject $cs -ResultClassName Msvm_Keyboard -ErrorAction SilentlyContinue | Select-Object -First 1
                    }
                    if ($kb) {
                        $r = Invoke-CimMethod -InputObject $kb -MethodName TypeKey -Arguments @{ keyCode = [uint32]0x20 }
                        if ($r.ReturnValue -eq 0) { $result.KeysSent++ }
                    }
                } catch { $kb = $null }
                Start-Sleep -Milliseconds 400
            }
            $result.Reason = 'pressed keys to boot from DVD'
        """;

    /// <summary>
    /// Hard-resets a running VM (e.g. stuck on the "Boot Summary" failure page) and types Space so the
    /// install media's "Press any key" prompt is answered. Works regardless of how the VM was started.
    /// </summary>
    public static string ResetAndBootFromDvd(Guid id, int pressSeconds = 15) => Wrap(GetVm(id) + $$$"""
        $result = [pscustomobject]@{ KeysSent = 0; Reason = '' }
        $first = @((Get-VMFirmware -VM $vm).BootOrder)[0]
        $dev = if ($first) { $first.Device } else { $null }
        if (-not ($dev -and $dev.GetType().Name -eq 'DvdDrive' -and $dev.Path)) {
            throw {{{Ps.Q(Loc.T("ps.notDvdFirst"))}}}
        }
        if ($vm.State -eq 'Running') { Restart-VM -VM $vm -Force }
        elseif ($vm.State -eq 'Off') { Start-VM -VM $vm }
        else { throw ({{{Ps.Q(Loc.T("ps.badState"))}}} -f $vm.State) }
        {{{PressSpaceLoop(pressSeconds)}}}
        Out-Json $result
        """);

    /// <summary>Graceful guest shutdown through the shutdown integration service.</summary>
    public static string Shutdown(Guid id) => Wrap(GetVm(id) + """
        Stop-VM -VM $vm -Force
        """);

    /// <summary>Equivalent of pulling the power cord.</summary>
    public static string TurnOff(Guid id) => Wrap(GetVm(id) + """
        Stop-VM -VM $vm -TurnOff -Force
        """);

    /// <summary>Suspend to disk (saved state).</summary>
    public static string Save(Guid id) => Wrap(GetVm(id) + """
        Save-VM -VM $vm
        """);

    /// <summary>Freeze in memory.</summary>
    public static string Pause(Guid id) => Wrap(GetVm(id) + """
        Suspend-VM -VM $vm
        """);

    public static string Reset(Guid id) => Wrap(GetVm(id) + """
        Restart-VM -VM $vm -Force
        """);

    public static string DiscardSavedState(Guid id) => Wrap(GetVm(id) + """
        Remove-VMSavedState -VM $vm
        """);

    // ---------- snapshots ----------

    public static string CreateSnapshot(Guid id, string name) => Wrap(GetVm(id) + $$$"""
        Checkpoint-VM -VM $vm -SnapshotName {{{Ps.Q(name)}}}
        """);

    public static string RestoreSnapshot(Guid id, Guid snapshotId) => Wrap(GetVm(id) + GetSnapshot(snapshotId) + """
        Restore-VMSnapshot -VMSnapshot $snap -Confirm:$false
        """);

    public static string RenameSnapshot(Guid id, Guid snapshotId, string newName) => Wrap(GetVm(id) + GetSnapshot(snapshotId) + $$$"""
        Rename-VMSnapshot -VMSnapshot $snap -NewName {{{Ps.Q(newName)}}}
        """);

    public static string DeleteSnapshot(Guid id, Guid snapshotId, bool includeChildren) => Wrap(GetVm(id) + GetSnapshot(snapshotId) + (includeChildren
        ? "Remove-VMSnapshot -VMSnapshot $snap -IncludeAllChildSnapshots -Confirm:$false\n"
        : "Remove-VMSnapshot -VMSnapshot $snap -Confirm:$false\n"));

    // ---------- virtual switches ----------

    public static string ListSwitches() => Wrap("""
        $attached = @(Get-VMNetworkAdapter -VMName * -ErrorAction SilentlyContinue)
        $sw = @(Get-VMSwitch | Sort-Object Name | ForEach-Object {
            $n = $_.Name
            [pscustomobject]@{
                Id = $_.Id.ToString()
                Name = $n
                SwitchType = $_.SwitchType.ToString()
                Adapter = $_.NetAdapterInterfaceDescription
                VmCount = @($attached | Where-Object { $_.SwitchName -eq $n }).Count
            }
        })
        $ad = @(Get-NetAdapter -Physical -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq 'Up' } | Sort-Object Name | ForEach-Object {
            [pscustomobject]@{ Name = $_.Name; Description = $_.InterfaceDescription }
        })
        Out-Json ([pscustomobject]@{ Switches = $sw; Adapters = $ad })
        """);

    /// <param name="type">External, Internal or Private.</param>
    public static string CreateSwitch(string name, string type, string? adapterName, bool allowManagementOs)
    {
        if (type is not ("External" or "Internal" or "Private")) throw new ArgumentException("Unknown switch type: " + type, nameof(type));
        var create = type == "External"
            ? $"New-VMSwitch -Name $name -NetAdapterName {Ps.Q(adapterName ?? "")} -AllowManagementOS {Ps.B(allowManagementOs)} | Out-Null"
            : $"New-VMSwitch -Name $name -SwitchType {type} | Out-Null";
        return Wrap($$$"""
            $name = {{{Ps.Q(name)}}}
            if (Get-VMSwitch -Name $name -ErrorAction SilentlyContinue) { throw ({{{Ps.Q(Loc.T("ps.swExists"))}}} -f $name) }
            {{{create}}}
            Out-Json ([pscustomobject]@{ Name = $name })
            """);
    }

    public static string RemoveSwitch(string name) => Wrap($$$"""
        $name = {{{Ps.Q(name)}}}
        $sw = Get-VMSwitch -Name $name -ErrorAction SilentlyContinue
        if (-not $sw) { throw ({{{Ps.Q(Loc.T("ps.swNotFound"))}}} -f $name) }
        if ($sw.Id -eq [guid]'{{{SwitchInfoIds.DefaultSwitch}}}' -or $name -eq 'Default Switch') { throw {{{Ps.Q(Loc.T("ps.swDefault"))}}} }
        Remove-VMSwitch -VMSwitch $sw -Force
        """);

    public static string RenameSwitch(string oldName, string newName) => Wrap($$$"""
        $old = {{{Ps.Q(oldName)}}}
        $new = {{{Ps.Q(newName)}}}
        $sw = Get-VMSwitch -Name $old -ErrorAction SilentlyContinue
        if (-not $sw) { throw ({{{Ps.Q(Loc.T("ps.swNotFound"))}}} -f $old) }
        if ($sw.Id -eq [guid]'{{{SwitchInfoIds.DefaultSwitch}}}' -or $old -eq 'Default Switch') { throw {{{Ps.Q(Loc.T("ps.swDefault"))}}} }
        if ((Get-VMSwitch -Name $new -ErrorAction SilentlyContinue)) { throw ({{{Ps.Q(Loc.T("ps.swExists"))}}} -f $new) }
        Rename-VMSwitch -VMSwitch $sw -NewName $new
        """);

    // ---------- settings ----------

    public static string ApplySettings(Guid id, VmSettingsChange c)
    {
        var body = new System.Text.StringBuilder(GetVm(id));
        if (c.NeedsPoweredOff)
            body.AppendLine("if ($vm.State -ne 'Off') { throw " + Ps.Q(Loc.T("ps.needOffCpu")) + " }");
        if (c.ProcessorCount is int cpu)
            body.AppendLine($"Set-VMProcessor -VM $vm -Count {Ps.N(cpu)}");
        if (c.MemoryMB is long mem && c.DynamicMemory is bool dyn)
            body.AppendLine($"Set-VMMemory -VM $vm -StartupBytes ([int64]{Ps.N(mem)} * 1MB) -DynamicMemoryEnabled {Ps.B(dyn)}");
        else if (c.MemoryMB is long mem2)
            body.AppendLine($"Set-VMMemory -VM $vm -StartupBytes ([int64]{Ps.N(mem2)} * 1MB)");
        else if (c.DynamicMemory is bool dyn2)
            body.AppendLine($"Set-VMMemory -VM $vm -DynamicMemoryEnabled {Ps.B(dyn2)}");
        if (c.IsoPath is not null)
        {
            body.AppendLine("$dvd = Get-VMDvdDrive -VM $vm | Select-Object -First 1");
            if (c.IsoPath.Length == 0)
                body.AppendLine("if ($dvd) { Set-VMDvdDrive -VMDvdDrive $dvd -Path $null }");
            else
                body.AppendLine($$$"""
                    if ($dvd) { Set-VMDvdDrive -VMDvdDrive $dvd -Path {{{Ps.Q(c.IsoPath)}}} } else { Add-VMDvdDrive -VM $vm -Path {{{Ps.Q(c.IsoPath)}}} }
                    """);
        }
        if (c.Notes is not null)
            body.AppendLine($"Set-VM -VM $vm -Notes {Ps.Q(c.Notes)}");
        if (c.NewName is not null)
            body.AppendLine($"Rename-VM -VM $vm -NewName {Ps.Q(c.NewName)}");
        return Wrap(body.ToString());
    }

    /// <summary>
    /// Boot order: put the DVD first (needed for a fresh install), or the first hard disk
    /// (after installation so the guest stops showing "Press any key to boot from CD").
    /// </summary>
    public static string SetFirstBoot(Guid id, bool dvd) => Wrap(GetVm(id) + (dvd
        ? $$$"""
          $dev = Get-VMDvdDrive -VM $vm | Select-Object -First 1
          if (-not $dev) { throw {{{Ps.Q(Loc.T("ps.noDvd"))}}} }
          Set-VMFirmware -VM $vm -FirstBootDevice $dev
          """
        : $$$"""
          $dev = Get-VMHardDiskDrive -VM $vm | Select-Object -First 1
          if (-not $dev) { throw {{{Ps.Q(Loc.T("ps.noHdd"))}}} }
          Set-VMFirmware -VM $vm -FirstBootDevice $dev
          """));

    // ---------- guest network ----------

    /// <summary>
    /// Pushes an IPv4 configuration into a running Windows guest through the Hyper-V KVP integration
    /// service (Msvm_VirtualSystemManagementService.SetGuestNetworkAdapterConfiguration); no guest login needed.
    /// Static mode derives the address from the host's vEthernet adapter for the VM's switch (so it follows
    /// the Default Switch when its random subnet changes), picks a stable host part from the MAC, and uses
    /// the host's uplink DNS servers. Useful when the switch's DHCP/DNS is unavailable (e.g. ICS disabled by policy).
    /// </summary>
    public static string ConfigureGuestNetwork(Guid id, bool dhcp) => Wrap(GetVm(id) + $$$"""
        if ($vm.State -ne 'Running') { throw {{{Ps.Q(Loc.T("ps.needRunning"))}}} }
        $adapter = Get-VMNetworkAdapter -VM $vm | Select-Object -First 1
        if (-not $adapter) { throw {{{Ps.Q(Loc.T("ps.noNic"))}}} }
        if (-not $adapter.SwitchName) { throw {{{Ps.Q(Loc.T("ps.nicNoSwitch"))}}} }

        function ToInt([string]$ip) { $b = ([System.Net.IPAddress]::Parse($ip)).GetAddressBytes(); return [int64]$b[0] * 16777216 + [int64]$b[1] * 65536 + [int64]$b[2] * 256 + [int64]$b[3] }
        function ToIp([int64]$n) { return '{0}.{1}.{2}.{3}' -f (($n -shr 24) -band 255), (($n -shr 16) -band 255), (($n -shr 8) -band 255), ($n -band 255) }

        $info = [pscustomobject]@{ Mode = ''; Ip = ''; Mask = ''; Gateway = ''; Dns = @(); Switch = $adapter.SwitchName }
        if ({{{Ps.B(dhcp)}}}) {
            $info.Mode = 'DHCP'
        } else {
            $alias = 'vEthernet (' + $adapter.SwitchName + ')'
            $hostIf = Get-NetIPAddress -AddressFamily IPv4 -InterfaceAlias $alias -ErrorAction SilentlyContinue | Select-Object -First 1
            if (-not $hostIf) { throw ({{{Ps.Q(Loc.T("ps.hostIfMissing"))}}} -f $alias) }
            $prefix = [int]$hostIf.PrefixLength
            if ($prefix -lt 8 -or $prefix -gt 29) { throw ({{{Ps.Q(Loc.T("ps.badPrefix"))}}} -f $prefix) }
            $hostInt = ToInt $hostIf.IPAddress
            $maskInt = [int64]4294967296 - [int64][math]::Pow(2, 32 - $prefix)
            $net = $hostInt -band $maskInt
            $size = [int64][math]::Pow(2, 32 - $prefix)
            $macByte = [Convert]::ToInt32($adapter.MacAddress.Substring(10, 2), 16)
            $offset = 100 + ($macByte % 100)
            if ($offset -ge $size - 1) { $offset = 2 + ($macByte % ($size - 3)) }
            $ipInt = $net + $offset
            if ($ipInt -eq $hostInt) { $ipInt++ }
            $dns = @(Get-NetIPConfiguration | Where-Object { $_.IPv4DefaultGateway -and $_.InterfaceAlias -notlike 'vEthernet*' } |
                     ForEach-Object { $_.DNSServer } | Where-Object { $_.AddressFamily -eq 2 } |
                     ForEach-Object { $_.ServerAddresses } | Select-Object -Unique)
            if ($dns.Count -eq 0) { $dns = @($hostIf.IPAddress) }
            $info.Mode = 'Static'; $info.Ip = ToIp $ipInt; $info.Mask = ToIp $maskInt; $info.Gateway = $hostIf.IPAddress; $info.Dns = $dns
        }

        $ns = 'root\virtualization\v2'
        $cs = Get-WmiObject -Namespace $ns -Class Msvm_ComputerSystem -Filter ("Name='" + $vm.VMId.ToString() + "'")
        $vssd = $cs.GetRelated('Msvm_VirtualSystemSettingData') | Where-Object { $_.VirtualSystemType -eq 'Microsoft:Hyper-V:System:Realized' } | Select-Object -First 1
        $port = $vssd.GetRelated('Msvm_SyntheticEthernetPortSettingData') | Where-Object { $_.Address -eq $adapter.MacAddress } | Select-Object -First 1
        if (-not $port) { $port = $vssd.GetRelated('Msvm_SyntheticEthernetPortSettingData') | Select-Object -First 1 }
        $cfg = $port.GetRelated('Msvm_GuestNetworkAdapterConfiguration') | Select-Object -First 1
        if (-not $cfg) { throw {{{Ps.Q(Loc.T("ps.noGuestCfg"))}}} }
        $cfg.ProtocolIFType = 4096
        if ($info.Mode -eq 'DHCP') {
            $cfg.DHCPEnabled = $true
            $cfg.IPAddresses = @(); $cfg.Subnets = @(); $cfg.DefaultGateways = @(); $cfg.DNSServers = @()
        } else {
            $cfg.DHCPEnabled = $false
            $cfg.IPAddresses = @($info.Ip); $cfg.Subnets = @($info.Mask); $cfg.DefaultGateways = @($info.Gateway); $cfg.DNSServers = [string[]]$info.Dns
        }
        $svc = Get-WmiObject -Namespace $ns -Class Msvm_VirtualSystemManagementService
        $r = $svc.SetGuestNetworkAdapterConfiguration($cs.__PATH, @($cfg.GetText(1)))
        if ($r.ReturnValue -eq 4096) {
            $job = [wmi]$r.Job
            $deadline = (Get-Date).AddSeconds(60)
            while ($job.JobState -in 2, 3, 4 -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 300; $job = [wmi]$r.Job }
            if ($job.JobState -ne 7) { throw ({{{Ps.Q(Loc.T("ps.guestRejected"))}}} -f $job.ErrorDescription, $job.JobState) }
        } elseif ($r.ReturnValue -ne 0) {
            throw ({{{Ps.Q(Loc.T("ps.guestSetFail"))}}} -f $r.ReturnValue)
        }
        Out-Json $info
        """);

    // ---------- lifecycle ----------

    public static string Create(NewVmSpec s)
    {
        var useExisting = !string.IsNullOrWhiteSpace(s.ExistingVhdPath);
        var hasIso = !string.IsNullOrWhiteSpace(s.IsoPath);
        var hasSwitch = !string.IsNullOrWhiteSpace(s.SwitchName);

        return Wrap($$$"""
            $name = {{{Ps.Q(s.Name)}}}
            $root = {{{Ps.Q(s.RootPath)}}}
            if (Get-VM -Name $name -ErrorAction SilentlyContinue) { throw ({{{Ps.Q(Loc.T("ps.vmExists"))}}} -f $name) }
            # With the host's default folder, an explicit -Path makes New-VM fail ("Failed to create a new virtual machine")
            # for a non-elevated Hyper-V Administrators member; leaving it out lets the Hyper-V service use its own default.
            $hostCfg = Get-VMHost
            $isDefaultRoot = [string]::Equals($root.TrimEnd('\'), ([string]$hostCfg.VirtualMachinePath).TrimEnd('\'), [StringComparison]::OrdinalIgnoreCase)
            $vmDir = Join-Path $root $name
            if ($isDefaultRoot) { $vhd = Join-Path $hostCfg.VirtualHardDiskPath ($name + '.vhdx') }
            else { $vhd = Join-Path $vmDir ('Virtual Hard Disks\' + $name + '.vhdx') }
            # The default VM folder (ProgramData\Microsoft\Windows\Hyper-V) is not readable for a non-elevated user, where
            # Test-Path throws "Access is denied". Treat "cannot look" as "not there"; Hyper-V itself rejects a real clash.
            function Test-FileSafe($p) { try { return [bool](Test-Path -LiteralPath $p -ErrorAction Stop) } catch { return $false } }
            # A folder left behind by an earlier VM of the same name that this account may not open: say so plainly.
            # Only for a custom root; with the default folder nothing is created at <root>\<name> by us.
            if (-not $isDefaultRoot) {
                try { [void][System.IO.Directory]::GetFileSystemEntries($vmDir) }
                catch { if ($_.Exception.InnerException -is [System.UnauthorizedAccessException]) { throw ({{{Ps.Q(Loc.T("ps.vmDirDenied"))}}} -f $vmDir) } }
            }
            if ((-not {{{Ps.B(useExisting)}}}) -and (Test-FileSafe $vhd)) { throw ({{{Ps.Q(Loc.T("ps.vhdExists"))}}} -f $vhd) }
            $p = @{ Name = $name; Generation = 2; MemoryStartupBytes = ([int64]{{{Ps.N(s.MemoryMB)}}} * 1MB) }
            if (-not $isDefaultRoot) { $p.Path = $root }
            if ({{{Ps.B(hasSwitch)}}}) { $p.SwitchName = {{{Ps.Q(s.SwitchName ?? "")}}} }
            if ({{{Ps.B(useExisting)}}}) { $p.NoVHD = $true } else { $p.NewVHDPath = $vhd; $p.NewVHDSizeBytes = ([int64]{{{Ps.N(s.NewDiskSizeGB)}}} * 1GB) }
            $vm = New-VM @p
            try {
                if ({{{Ps.B(useExisting)}}}) { Add-VMHardDiskDrive -VM $vm -Path {{{Ps.Q(s.ExistingVhdPath ?? "")}}} }
                Set-VMProcessor -VM $vm -Count {{{Ps.N(s.ProcessorCount)}}}
                Set-VMMemory -VM $vm -DynamicMemoryEnabled {{{Ps.B(s.DynamicMemory)}}}
                Set-VM -VM $vm -AutomaticCheckpointsEnabled $false -CheckpointType Standard -AutomaticStopAction ShutDown
                Set-VMFirmware -VM $vm -EnableSecureBoot On -SecureBootTemplate 'MicrosoftWindows'
                if ({{{Ps.B(s.EnableTpm)}}}) {
                    Set-VMKeyProtector -VM $vm -NewLocalKeyProtector
                    Enable-VMTPM -VM $vm
                }
                if ({{{Ps.B(hasIso)}}}) {
                    $dvd = Add-VMDvdDrive -VM $vm -Path {{{Ps.Q(s.IsoPath ?? "")}}} -Passthru
                    Set-VMFirmware -VM $vm -FirstBootDevice $dvd
                }
            } catch {
                $err = $_.Exception.Message
                Remove-VM -VM $vm -Force -ErrorAction SilentlyContinue
                if ((-not {{{Ps.B(useExisting)}}}) -and (Test-FileSafe $vhd)) { Remove-Item -LiteralPath $vhd -Force -ErrorAction SilentlyContinue }
                throw ({{{Ps.Q(Loc.T("ps.configFailed"))}}} -f $err)
            }
            Out-Json ([pscustomobject]@{ Id = $vm.VMId.ToString(); Name = $vm.Name })
            """);
    }

    /// <summary>
    /// <paramref name="turnOff"/> / <paramref name="discardSaved"/> must only be true when the user has confirmed that
    /// warning: the VM may have changed state since the UI last looked, and then nothing may be touched.
    /// </summary>
    public static string Delete(Guid id, bool deleteDisks, bool turnOff = false, bool discardSaved = false) => Wrap(GetVm(id) + $$$"""
        if ($vm.State -eq 'Saved') {
            if (-not {{{Ps.B(discardSaved)}}}) { throw ({{{Ps.Q(Loc.T("ps.deleteStateChanged"))}}} -f $vm.State) }
        } elseif ($vm.State -ne 'Off') {
            if (-not {{{Ps.B(turnOff)}}}) { throw ({{{Ps.Q(Loc.T("ps.deleteStateChanged"))}}} -f $vm.State) }
            Stop-VM -VM $vm -TurnOff -Force
            $vm = Get-VM -Id $vm.VMId
            if ($vm.State -ne 'Off') { throw {{{Ps.Q(Loc.T("ps.needOffDelete"))}}} }
        }
        $files = New-Object System.Collections.Generic.List[string]
        if ({{{Ps.B(deleteDisks)}}}) {
            $drives = @(Get-VMHardDiskDrive -VM $vm) + @(Get-VMSnapshot -VM $vm | ForEach-Object { Get-VMHardDiskDrive -VMSnapshot $_ })
            foreach ($d in $drives) {
                $cur = $d.Path
                while ($cur -and -not $files.Contains($cur)) {
                    $files.Add($cur)
                    $cur = $(try { (Get-VHD -Path $cur).ParentPath } catch { $null })
                }
            }
        }
        Remove-VM -VM $vm -Force
        $failed = @()
        foreach ($f in $files) {
            # Files under the protected Hyper-V folder cannot be inspected or removed without elevation: report, don't crash.
            try {
                if (Test-Path -LiteralPath $f -ErrorAction Stop) { Remove-Item -LiteralPath $f -Force -ErrorAction Stop }
            } catch { $failed += $f }
        }
        if ($failed.Count -gt 0) { throw ({{{Ps.Q(Loc.T("ps.deleteLeftovers"))}}} + "`n" + ($failed -join "`n")) }
        """);

    public static string Export(Guid id, string destination) => Wrap(GetVm(id) + $$$"""
        Export-VM -VM $vm -Path {{{Ps.Q(destination)}}}
        """);

    public static string Import(string vmcxPath, string destination) => Wrap($$$"""
        $dest = {{{Ps.Q(destination)}}}
        $vm = Import-VM -Path {{{Ps.Q(vmcxPath)}}} -Copy -GenerateNewId -VirtualMachinePath $dest -SnapshotFilePath $dest -SmartPagingFilePath $dest -VhdDestinationPath (Join-Path $dest 'Virtual Hard Disks')
        Out-Json ([pscustomobject]@{ Id = $vm.VMId.ToString(); Name = $vm.Name })
        """);
}
