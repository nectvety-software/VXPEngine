# Reads the installer's Windows Installer tables directly and proves the MSI carries
# a working setup wizard.
#
# The MSI is the only published artifact, so it has to answer a double-click with the
# same page set the retired NSIS build gave: welcome, install folder, verify ready,
# progress, finish. A build that loses the WixUIExtension reference still produces an
# MSI that installs correctly under /qn, which is exactly why this gate reads the
# tables instead of trusting the link result.
#
# Two traps this file is written around:
#   - Literal SQL is single-quoted. WiX columns are delimited with backticks and
#     PowerShell expands `v and `t inside double quotes to a vertical tab and a tab, so
#     "SELECT `Value` FROM `Property`" silently asks for <VT>alue<VT> and reads back
#     empty instead of erroring. Interpolated queries double their backticks.
#   - MSI SQL column names are case-sensitive but PowerShell variables are not, so no
#     variable here differs from another only by case.

function Get-MsiTableNames {
    param([Parameter(Mandatory)][string]$Package)
    @(Read-MsiTable -Package $Package -Sql 'SELECT `Name` FROM `_Tables`' | ForEach-Object { $_[0] })
}

function Read-MsiTable {
    <#
        Runs one MSI SQL statement against a read-only handle and returns a list of
        string rows. Every failure throws: Windows Installer's COM wrapper reports a
        missing table and a malformed statement with the same terse "OpenView,Sql"
        message, so this function cannot tell them apart and must not guess. Callers
        that tolerate an absent table check Get-MsiTableNames first.
    #>
    param(
        [Parameter(Mandatory)][string]$Package,
        [Parameter(Mandatory)][string]$Sql,
        [int]$Columns = 1
    )
    $installer = New-Object -ComObject WindowsInstaller.Installer
    $flags = [Reflection.BindingFlags]::InvokeMethod
    $get = [Reflection.BindingFlags]::GetProperty
    $database = $installer.GetType().InvokeMember('OpenDatabase', $flags, $null, $installer, @($Package, 0))
    $view = $null
    try {
        try {
            $view = $database.GetType().InvokeMember('OpenView', $flags, $null, $database, @($Sql))
        } catch {
            throw "MSI query failed against ${Package}: $Sql"
        }
        $view.GetType().InvokeMember('Execute', $flags, $null, $view, $null) | Out-Null
        $rows = New-Object System.Collections.Generic.List[object]
        while ($true) {
            $record = $view.GetType().InvokeMember('Fetch', $flags, $null, $view, $null)
            if ($null -eq $record) { break }
            $row = New-Object string[] $Columns
            for ($field = 1; $field -le $Columns; $field++) {
                $value = $record.GetType().InvokeMember('StringData', $get, $null, $record, @($field))
                $row[$field - 1] = if ($null -eq $value) { '' } else { [string]$value }
            }
            $rows.Add($row)
        }
        return $rows
    } finally {
        if ($null -ne $view) { $view.GetType().InvokeMember('Close', $flags, $null, $view, $null) | Out-Null }
    }
}

function Test-MsiCondition {
    <#
        Evaluates the Windows Installer conditional language over a fresh install and
        returns True, False or $null when the answer depends on a property the table
        cannot know (costing, disk space, a repair flag set at run time).

        This exists because WiX's dialog set is one table for three flows. First-time
        install, repair and remove all publish from VerifyReadyDlg's Back button, and the
        maintenance rows carry a higher Ordering than the install row, so sorting on
        Ordering alone reports that Back leaves the wizard for the maintenance page. It
        does not: those rows are conditioned on Installed, which is false here. Reading
        the conditions is the only way this gate can describe the wizard a user actually
        gets, so a row is kept unless its condition provably fails.
    #>
    param([AllowEmptyString()][string]$Condition)

    if ([string]::IsNullOrWhiteSpace($Condition)) { return $true }

    # Properties that are defined false on a launch with nothing installed yet.
    $fresh = @('Installed', 'PATCH', 'REPAIR', 'MODIFY', 'UNINSTALL')
    $pattern = '\s*(?:(?<op><>|<=|>=|=|<|>)|\((?!\s*(?<op><>|<=|>=|=|<|>))|\)|(?<word>"[^"]*"|''[^'']*''|[A-Za-z_$][A-Za-z0-9_.$]*)|\s+)'
    $tokens = New-Object System.Collections.Generic.List[object]
    $text = $Condition
    while ($text.Length -gt 0) {
        $match = [regex]::Match($text, $pattern)
        if (-not $match.Success -or $match.Length -eq 0) {
            # Not a condition this parser claims to understand; treat the whole row as
            # reachable instead of silently dropping a real navigation step.
            return $null
        }
        $text = $text.Substring($match.Length)
        if ($match.Groups['op'].Success) { $tokens.Add(@{ Kind = 'op'; Text = $match.Groups['op'].Value }); continue }
        $literal = $match.Value.Trim()
        if ($literal.Length -eq 0) { continue }
        if ($literal -eq '(') { $tokens.Add(@{ Kind = 'open'; Text = $literal }); continue }
        if ($literal -eq ')') { $tokens.Add(@{ Kind = 'close'; Text = $literal }); continue }
        $upper = $literal.ToUpperInvariant()
        if ($upper -in @('AND', 'OR', 'NOT')) { $tokens.Add(@{ Kind = $upper.ToLowerInvariant(); Text = $literal }); continue }
        $tokens.Add(@{ Kind = 'term'; Text = $literal })
    }
    if ($tokens.Count -eq 0) { return $true }

    $position = 0

    function Get-TermValue([string]$Text) {
        if ($Text.Length -ge 2 -and (($Text[0] -eq '"' -and $Text[-1] -eq '"') -or ($Text[0] -eq "'" -and $Text[-1] -eq "'"))) {
            return $Text.Substring(1, $Text.Length - 2)
        }
        if ($Text -match '^-?\d+$') { return $Text }
        if ($fresh -contains $Text) { return '' }
        return $null
    }

    function Compare-Terms([string]$Left, [string]$Right, [string]$Operator) {
        $a = Get-TermValue $Left
        $b = Get-TermValue $Right
        if ($null -eq $a -or $null -eq $b) { return $null }
        $numeric = $a -match '^-?\d+$' -and $b -match '^-?\d+$'
        if ($numeric) { $left = [long]$a } else { $left = $a }
        if ($numeric) { $right = [long]$b } else { $right = $b }
        $order = if ($numeric) { [Math]::Sign($left - $right) } else { [Math]::Sign([String]::Compare($left, $right, $true)) }
        switch ($Operator) {
            '='  { return ($order -eq 0) }
            '<>' { return ($order -ne 0) }
            '<'  { return ($order -lt 0) }
            '<=' { return ($order -le 0) }
            '>'  { return ($order -gt 0) }
            '>=' { return ($order -ge 0) }
        }
        return $null
    }

    function Combine-Logic([object]$Left, [object]$Right, [string]$Operator) {
        # Kleene three-valued logic: $null is "unknown".
        if ($Operator -eq 'OR') {
            if ($Left -eq $true -or $Right -eq $true) { return $true }
            if ($null -eq $Left -or $null -eq $Right) { return $null }
            return $false
        }
        if ($Left -eq $false -or $Right -eq $false) { return $false }
        if ($null -eq $Left -or $null -eq $Right) { return $null }
        return $true
    }

    function Parse-Or() {
        $result = Parse-And
        while ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'or') {
            $position++
            $result = Combine-Logic $result (Parse-And) 'OR'
        }
        return $result
    }

    function Parse-And() {
        $result = Parse-Not
        while ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'and') {
            $position++
            $result = Combine-Logic $result (Parse-Not) 'AND'
        }
        return $result
    }

    function Parse-Not() {
        if ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'not') {
            $position++
            $inner = Parse-Not
            if ($null -eq $inner) { return $null }
            return (-not [bool]$inner)
        }
        return Parse-Comparison
    }

    function Parse-Comparison() {
        if ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'open') {
            $position++
            $inner = Parse-Or
            if ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'close') { $position++ }
            return $inner
        }
        if ($position -ge $tokens.Count -or $tokens[$position].Kind -ne 'term') { return $null }
        $left = $tokens[$position].Text
        $position++
        if ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'op') {
            $operator = $tokens[$position].Text
            $position++
            if ($position -lt $tokens.Count -and $tokens[$position].Kind -eq 'term') {
                $right = $tokens[$position].Text
                $position++
                return Compare-Terms $left $right $operator
            }
            return $null
        }
        $value = Get-TermValue $left
        if ($null -eq $value) { return $null }
        return ($value -ne '' -and $value -ne '0')
    }

    $answer = Parse-Or
    if ($answer -is [array]) { $answer = $answer[0] }
    return $answer
}

function Assert-WizardUi {
    param(
        [Parameter(Mandatory)][string]$Path,
        [string]$ExpectedFolderDirectory = 'INSTALLFOLDER',
        [switch]$Quiet
    )
    $package = (Resolve-Path -LiteralPath $Path).Path
    $name = [IO.Path]::GetFileName($package)
    $failures = New-Object System.Collections.Generic.List[string]

    # A Windows Installer database without these tables is a silent-install package: it
    # lays files down but paints nothing. Detecting that by table list rather than by a
    # failed query is deliberate - the COM layer reports 'no such table' and 'bad SQL'
    # identically, and a release gate that cannot tell them apart reports a packaging
    # defect as a script defect.
    $tables = Get-MsiTableNames -Package $package
    $required = @('Dialog', 'Control', 'ControlEvent', 'InstallUISequence', 'InstallExecuteSequence', 'Property', 'Directory')
    $absent = @($required | Where-Object { $tables -notcontains $_ })
    if ($absent.Count -gt 0) {
        throw ("Installer has no wizard: $name carries no $($absent -join ', ') table. The MSI is the " +
            'shipped artifact, so it must run the setup UI itself - check that light links with ' +
            '-ext WixUIExtension and that VXPEngine.wxs still references the VXPEngineWizard fragment.')
    }

    $dialogs = @(Read-MsiTable -Package $package -Sql 'SELECT `Dialog` FROM `Dialog`' |
        ForEach-Object { $_[0] })
    if ($dialogs.Count -eq 0) {
        throw "Installer has no wizard: $name has an empty Dialog table."
    }

    # WiX v3 names the completion page ExitDialog; FinishDlg is the v4 name, so asking
    # for it here would fail a correct build.
    $pages = [ordered]@{
        WelcomeDlg     = 'welcome'
        InstallDirDlg  = 'install folder'
        VerifyReadyDlg = 'verify ready'
        ProgressDlg    = 'progress'
        ExitDialog     = 'finish'
    }
    foreach ($page in $pages.Keys) {
        if ($dialogs -notcontains $page) {
            $failures.Add("wizard page missing from the Dialog table: $page ($($pages[$page]))")
            continue
        }
        $controls = @(Read-MsiTable -Package $package `
            -Sql "SELECT ``Control`` FROM ``Control`` WHERE ``Dialog_`` = '$page'" | ForEach-Object { $_[0] })
        if ($controls.Count -eq 0) {
            $failures.Add("wizard page $page has no controls, so it would render blank")
        }
    }

    # Dialog_ | Control_ | Event | Argument | Condition | Ordering
    $events = @(Read-MsiTable -Package $package -Columns 6 `
        -Sql 'SELECT `Dialog_`, `Control_`, `Event`, `Argument`, `Condition`, `Ordering` FROM `ControlEvent`')

    # Everything below walks the fresh-install path only: a publish whose condition
    # provably fails on a machine with nothing installed yet can never be the page a
    # first-time user sees, so it must not win a navigation comparison.
    $active = @($events | Where-Object { (Test-MsiCondition -Condition $_[4]) -ne $false })

    # Windows Installer fires every publish whose condition passes and paints the
    # highest-ordered NewDialog target, so 'a row exists' is not the claim - 'this row
    # wins' is. These nested helpers read $active and $failures from the enclosing
    # function scope, which is PowerShell's normal dynamic scoping.
    function Get-Winner {
        param([string]$Dialog, [string]$Control, [string]$Event)
        $candidates = @($active | Where-Object { $_[0] -eq $Dialog -and $_[1] -eq $Control -and $_[2] -eq $Event })
        if ($candidates.Count -eq 0) { return $null }
        return $candidates | Sort-Object { [int]$_[5] } -Descending | Select-Object -First 1
    }

    function ResolveHop {
        param([string]$Dialog, [string]$Control, [string]$Want, [string]$Why)
        $winner = Get-Winner -Dialog $Dialog -Control $Control -Event 'NewDialog'
        if ($null -eq $winner) {
            $failures.Add("$Dialog/$Control opens no page at all, so $Why")
            return
        }
        if ($winner[3] -ne $Want) {
            $failures.Add("$Dialog/$Control resolves to '$($winner[3])', expected $Want - $Why")
        }
    }

    # Welcome -> folder is the licence-page bypass. WixUI_InstallDir also publishes
    # Welcome -> LicenseAgreementDlg at a lower ordering, and a winning hop that is
    # conditional would let a plain launch fall back onto it, so the target and the
    # condition are both checked.
    $fromWelcome = Get-Winner -Dialog 'WelcomeDlg' -Control 'Next' -Event 'NewDialog'
    if ($null -eq $fromWelcome) {
        $failures.Add('WelcomeDlg has no Next button that opens a page, so the wizard cannot start')
    } elseif ($fromWelcome[3] -ne 'InstallDirDlg') {
        $failures.Add("Welcome/Next resolves to '$($fromWelcome[3])', not InstallDirDlg - the licence page is still in the path")
    } elseif ($fromWelcome[4] -ne '1') {
        $failures.Add("the winning Welcome/Next hop is conditional ('$($fromWelcome[4])'), so a plain launch can skip the folder page")
    }

    ResolveHop -Dialog 'InstallDirDlg' -Control 'Back' -Want 'WelcomeDlg' -Why 'a wrong folder choice is a dead end'
    ResolveHop -Dialog 'InstallDirDlg' -Control 'Next' -Want 'VerifyReadyDlg' -Why 'the folder page never confirms a choice'
    ResolveHop -Dialog 'VerifyReadyDlg' -Control 'Back' -Want 'InstallDirDlg' -Why 'the ready page cannot be corrected'

    # VerifyReady's Install button ends the dialog loop with Return; the engine then
    # costs and installs and paints ProgressDlg from InstallUISequence. A wizard whose
    # last button does nothing is a wizard that never installs.
    $install = Get-Winner -Dialog 'VerifyReadyDlg' -Control 'Install' -Event 'EndDialog'
    if ($null -eq $install -or $install[3] -ne 'Return') {
        $found = if ($null -eq $install) { 'nothing' } else { "'$($install[3])'" }
        $failures.Add("VerifyReadyDlg/Install does not end the dialog with Return (resolved to $found)")
    }

    # The licence page must not win from any button, otherwise the override block in
    # VXPEngine.wxs drifted and double-clicking shows WiX's own MIT text as if it were
    # the product's.
    $licenceHops = @($active | Where-Object { $_[2] -eq 'NewDialog' -and $_[3] -eq 'LicenseAgreementDlg' })
    foreach ($hop in $licenceHops) {
        $winner = Get-Winner -Dialog $hop[0] -Control $hop[1] -Event 'NewDialog'
        if ($null -ne $winner -and $winner[3] -eq 'LicenseAgreementDlg') {
            $failures.Add("$($hop[0])/$($hop[1]) still resolves to LicenseAgreementDlg")
        }
    }

    # The sequence tables name their foreign key 'Action' with no trailing underscore,
    # unlike Dialog_ and Control_ in ControlEvent. Asking for `Action_` here fails the
    # query rather than returning zero rows, which is the correct loud outcome.
    #
    # Only the dialog actions and the costing actions live in InstallUISequence; the
    # install itself is driven from InstallExecuteSequence, and the folder page is
    # reached by a publish rather than by a sequence entry, so neither belongs here.
    $sequences = @(Read-MsiTable -Package $package -Sql 'SELECT `Action` FROM `InstallUISequence`' |
        ForEach-Object { $_[0] })
    foreach ($action in @('WelcomeDlg', 'PrepareDlg', 'ProgressDlg', 'ExitDialog', 'CostFinalize', 'ExecuteAction')) {
        if ($sequences -notcontains $action) {
            $failures.Add("InstallUISequence has no $action entry, so that wizard step never runs")
        }
    }
    $execute = @(Read-MsiTable -Package $package -Sql 'SELECT `Action` FROM `InstallExecuteSequence`' |
        ForEach-Object { $_[0] })
    foreach ($action in @('InstallFiles', 'InstallFinalize')) {
        if ($execute -notcontains $action) {
            $failures.Add("InstallExecuteSequence has no $action entry, so the wizard has nothing to show progress for")
        }
    }

    # WIXUI_INSTALLDIR names the directory the folder page edits. Without it the page
    # shows a path the harvest ignores, and the Publish overrides keyed on the dialog
    # set never evaluate.
    $setId = @(Read-MsiTable -Package $package `
        -Sql "SELECT ``Value`` FROM ``Property`` WHERE ``Property`` = 'WIXUI_INSTALLDIR'")
    if ($setId.Count -eq 0) {
        $failures.Add('Property table has no WIXUI_INSTALLDIR, so the folder page edits nothing')
    } elseif ($setId[0][0] -ne $ExpectedFolderDirectory) {
        $failures.Add("WIXUI_INSTALLDIR is '$($setId[0][0])', expected $ExpectedFolderDirectory")
    }

    # WiX's <Directory Name="..."> lands in the Directory table's DefaultDir column;
    # `Target` is only the XML attribute name and asking the database for it fails the
    # query outright.
    $target = @(Read-MsiTable -Package $package `
        -Sql "SELECT ``DefaultDir`` FROM ``Directory`` WHERE ``Directory`` = '$ExpectedFolderDirectory'")
    if ($target.Count -eq 0) {
        $failures.Add("no $ExpectedFolderDirectory directory entry for the wizard to change")
    } elseif ([string]::IsNullOrWhiteSpace($target[0][0])) {
        $failures.Add("$ExpectedFolderDirectory has an empty DefaultDir, so the folder page shows no name")
    }

    if ($failures.Count) {
        $detail = ($failures | ForEach-Object { "  - $_" }) -join [Environment]::NewLine
        throw "Installer wizard is incomplete for ${name}:$([Environment]::NewLine)$detail"
    }

    $controlCount = @(Read-MsiTable -Package $package -Sql 'SELECT `Control` FROM `Control`').Count
    if (-not $Quiet) {
        Write-Host ('[Installer UI] {0}: {1} wizard pages, {2} controls, {3} publish rows' -f `
            $name, $dialogs.Count, $controlCount, $events.Count)
    }
    return [pscustomobject]@{
        Package       = $package
        Dialogs       = $dialogs.Count
        Controls      = $controlCount
        ControlEvents = $events.Count
        Pages         = $pages.Keys -join ','
    }
}
