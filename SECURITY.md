# Security policy
This policy applies to FrightWorks projects, including **Night of 100 Frights**, **UnMasked**, and future releases.

## Supported versions
Security fixes are intended for the latest stable release of each project.

| Version | Security updates |
| --- | --- |
| Latest stable release | Supported |
| Older stable releases | Not supported |
| Development and prerelease builds | Best effort |



If you’re using an older release, please check whether the issue also affects the latest version. You may still report an issue if updating isn’t possible.


## Reporting a vulnerability


Please **do not disclose suspected vulnerabilities in public issues, discussions, or pull requests** before maintainers have had an opportunity to investigate.

1. Open the affected repository’s **Security** tab.
2. Select **Report a vulnerability** and submit a private report.
3. If that option isn’t available, contact a project maintainer privately. Discord is a good place to start. 


## What to include
A useful report includes:

- The affected project, version, operating system, and component, such as the game, launcher, installer, or updater.
- A description of the vulnerability and its potential impact.
- Steps to reproduce it, including relevant settings.
- Sanitized logs or screenshots, if they help explain the issue.
- Whether the issue affects the latest stable release.

Please **do not include passwords, access tokens, personal information, save files, or copyrighted game files**. If additional material is needed, a maintainer can discuss a safe way to provide it.

## What happens next
Maintainers will review reports as time permits, investigate the issue, and may ask for more information. If a fix is appropriate, they may release an update and publish a security advisory.

We cannot guarantee a particular response or fix timeline. Please coordinate public disclosure with the maintainers and allow reasonable time for investigation and remediation.

## Scope
Reports may concern security issues in a FrightWorks game, launcher, installer, updater, or bundled component. Examples include unexpected code execution, unsafe handling of downloaded files, or exposure of sensitive information.

For ordinary bugs or compatibility problems that do not create a security risk, please use the affected project’s public issue tracker instead.

FrightWorks games are primarily played offline, while launchers and updaters download resources from GitHub and other third-party sources. Security risks may therefore involve those downloads, the launcher, WiiCompiled, or other dependencies. Offline games can still have vulnerabilities, and optional features may communicate with other applications or services.


Please report suspected issues affecting FrightWorks privately, even if a third-party component may be involved. Maintainers can help determine where the report belongs.

## Testing responsibly
When investigating, use your own systems and data or obtain permission from their owner. Avoid accessing other users’ information, disrupting services, or distributing harmful files. Stop and report the issue privately if further testing could put others at risk.
