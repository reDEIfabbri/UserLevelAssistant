# Offers the encrypted profile of this image once, on the first console.
if [ -f /usr/lib/ula-rescue/profile.age ] && [ ! -e /run/ula-rescue-profile.loaded ]; then
    case "$(tty)" in
        /dev/tty1|/dev/ttyS*)
            for _ in 1 2 3; do
                printf 'This image has a saved profile. Load it? [Y/n] '
                read -r answer || break
                case "$answer" in [Nn]*) break ;; esac
                if sudo ula-rescue-profile unlock; then break; fi
                [ ! -e /run/ula-rescue-profile.loaded ] || break
            done
            unset answer ;;
    esac
    [ -e /run/ula-rescue-profile.loaded ] || echo "To load the profile later: sudo ula-rescue-profile unlock"
fi
