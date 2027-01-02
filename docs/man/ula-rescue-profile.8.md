---
title: ULA-RESCUE-PROFILE
section: 8
header: System Administration
footer: UserLevelAssistant
date: January 2027
---

<!-- Source of man/ula-rescue-profile.8. Edit this file, then run `make man`. -->

## NAME

ula-rescue-profile - save settings for the ULA rescue image, and load them

## SYNOPSIS

**ula-rescue-profile export** *file.age*

**ula-rescue-profile import** *file.age*

**ula-rescue-profile check** *folder*|*file.age*

**ula-rescue-profile unlock**

## DESCRIPTION

A profile holds settings and logins for the rescue image of UserLevelAssistant, so that nobody has to type them at a broken computer. **ula-rescue-profile** makes one from a running system and loads one in the rescue system.

It needs root and a person at a terminal. The AI has no access to it and is not told about it.

## COMMANDS

**export** *file.age*
:   Save settings of this system to a new file, encrypted with a passphrase. Secrets, NetworkManager connections (Wi-Fi, Ethernet, WireGuard) and your own certificate authorities are offered in a numbered list; type the numbers you want. Only names are shown. Enter takes only the API key of the AI model in use. The keyboard layout, the time zone, the AI model and *config.toml* are always saved. An existing file is never replaced.

**import** *file.age*
:   Show what is in the file, ask, and load it. This works only in the running rescue image, once after each start.

**check** *folder*|*file.age*
:   Test whether this is a valid profile.

**unlock**
:   Load the encrypted profile that was built into this rescue image.

## WHAT IS NOT SAVED

Sign-in tokens (**ula auth login**), tasks, logs, undo data, SSH keys, and the host name are never saved. Neither are networks that were not set up with NetworkManager, passwords that are kept in a user's keyring, and the interface names and hardware addresses of connections.

In the saved *config.toml*, **approval_policy** is the stricter of the file and the preference (**ula pref**), **strict_local_llm** is **true** if it is in use, and **listen_http** is left out.

## EXIT STATUS

**0**
:   Success.

**1**
:   Failed, or the answer was no.

**2**
:   Wrong usage, or the profile has a mistake.

**3**
:   Refused: no terminal, or **import** on an installed system.

**4**
:   The package **age** is missing, or **ulad** does not answer.

## NOTES

The file protects your logins only as well as its passphrase does: nothing limits how often someone can guess. If you leave the passphrase empty, **age** makes up a good one and shows it. To make a lost file useless, cancel the keys in it.

## SEE ALSO

**ula**(1), **ula-config**(5), **ulad**(8), **age**(1)
