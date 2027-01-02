Name:       carfish
Summary:    Android Auto projection for Sailfish OS
Version:    1.0.0
# A release candidate: sorts before the final 1.0.0-1 (rpm puts a release that
# starts with a letter below one that starts with a number).
Release:    rc5
# carfish-doom (thirdparty/doom, id Software's DOOM source release) is GPLv2.
License:    GPLv3 and GPLv2
URL:        https://example.org/carfish
Source0:    %{name}-%{version}.tar.bz2
Requires:   sailfishsilica-qt5 >= 0.10.9
Requires:   bluez5
Requires:   connman
Requires:   gstreamer1.0-plugins-base
Requires:   gstreamer1.0-plugins-good
# Native map pane: QtLocation OSM tiles + GPS via geoclue (Jolla repo packages).
Requires:   qt5-qtlocation
Requires:   qt5-qtdeclarative-import-location
Requires:   qt5-qtdeclarative-import-positioning
Requires:   qt5-plugin-geoservices-osm
Requires:   qt5-plugin-position-geoclue
Recommends: geoclue-provider-hybris-binder
# The car UI rounds its album art with OpacityMask.
Requires:   qt5-qtgraphicaleffects
# Phone (dialer) pane: contacts + recent calls + the voicecall-manager daemon.
Requires:   voicecall-qt5
Requires:   libcommhistory-qt5
Requires:   qtcontacts-sqlite-qt5
# carfish-helper reads the (privileged) contacts DB via QSqlDatabase/SQLite.
Requires:   qt5-plugin-sqldriver-sqlite
# hardware H.264 encoder (droidvenc) on real devices
Recommends: gstreamer1.0-droid
# AAC media audio, for the few head units that ask for it instead of PCM.
Recommends: gstreamer1.0-libav
BuildRequires:  pkgconfig(sailfishapp) >= 1.0.2
BuildRequires:  pkgconfig(Qt5Core)
BuildRequires:  pkgconfig(Qt5Network)
BuildRequires:  pkgconfig(Qt5DBus)
BuildRequires:  pkgconfig(Qt5Sql)
BuildRequires:  pkgconfig(Qt5Qml)
BuildRequires:  pkgconfig(Qt5Quick)
BuildRequires:  pkgconfig(openssl)
BuildRequires:  pkgconfig(protobuf-lite)
BuildRequires:  protobuf-compiler
BuildRequires:  pkgconfig(gstreamer-1.0)
BuildRequires:  pkgconfig(gstreamer-app-1.0)
BuildRequires:  pkgconfig(gstreamer-video-1.0)
BuildRequires:  pkgconfig(glesv2)
# Phone pane backends: QtContacts (address book) + libcommhistory (call log).
BuildRequires:  pkgconfig(Qt5Contacts)
BuildRequires:  pkgconfig(commhistory-qt5)
BuildRequires:  desktop-file-utils
BuildRequires:  cmake
# For building the bundled openh264 static library (codec/ sources, NEON asm).
BuildRequires:  make
BuildRequires:  gcc-c++

%description
Projects a car-optimised Sailfish OS UI to an Android Auto head unit over
USB (Android Open Accessory) or wireless (Bluetooth RFCOMM + WiFi + TCP).

%prep
%setup -q -n %{name}-%{version}

%build
# Shown in the app and written to carfish.log (sfdk adds a git suffix to dev builds).
%cmake -DCARFISH_VERSION=%{version}-%{release}
%make_build

%install
%make_install

desktop-file-install --delete-original \
  --dir %{buildroot}%{_datadir}/applications \
   %{buildroot}%{_datadir}/applications/*.desktop

# Install the AOA udev rule where udev actually reads it. On this device udev
# scans /lib/udev/rules.d (a real directory, NOT a symlink to /usr/lib) and
# ignores /usr/lib/udev/rules.d, so the rule must go in /lib. The name sorts
# after the stock /lib/udev/rules.d/999-android-system.rules so our MODE wins.
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/999-carfish-aoa.rules \
   %{buildroot}/lib/udev/rules.d/999-carfish-aoa.rules

# Install the connman D-Bus policy so the app may join the head unit's WiFi.
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/carfish-dbus.conf \
   %{buildroot}%{_datadir}/dbus-1/system.d/carfish.conf

# Privileged WiFi/routing helper: D-Bus policy, bus-activation and systemd unit.
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/carfish-helper-dbus.conf \
   %{buildroot}%{_datadir}/dbus-1/system.d/carfish-helper.conf
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/org.carfish.Helper.service \
   %{buildroot}%{_datadir}/dbus-1/system-services/org.carfish.Helper.service
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/carfish-helper.service \
   %{buildroot}%{_unitdir}/carfish-helper.service

# Session-bus activation: a geo: link opened while the app isn't running
# starts it (see carfish-open-url.desktop).
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/org.carfish.App.service \
   %{buildroot}%{_datadir}/dbus-1/services/org.carfish.App.service

# User unit: carfish-autostartd, which starts Android Auto when a car connects
# over Bluetooth or USB (enabled by the app).
install -D -m 0644 %{buildroot}%{_datadir}/%{name}/config/carfish-autostart.service \
   %{buildroot}/usr/lib/systemd/user/carfish-autostart.service

%post
# Load the new udev rule and apply it to an already-present accessory node so
# wired Android Auto works without replugging. Trigger that one node only: a
# trigger for all of "misc" makes udev re-apply the stock rules to every misc
# device, which on the Jolla Phone (JP2601) resets /dev/uinput to an owner the
# fingerprint HAL cannot open, and fingerprint unlock is lost at the HAL's
# next restart.
udevadm control --reload-rules >/dev/null 2>&1 || :
udevadm trigger --subsystem-match=misc --sysname-match=usb_accessory >/dev/null 2>&1 || :
# Make the system bus pick up the new D-Bus policies without a reboot.
dbus-send --system --type=method_call --dest=org.freedesktop.DBus \
    / org.freedesktop.DBus.ReloadConfig >/dev/null 2>&1 || :
# Enable and (re)start the privileged helper so wireless works on a stock
# Sailfish OS without putting the device user in the 'privileged' group.
systemctl daemon-reload >/dev/null 2>&1 || :
systemctl enable carfish-helper.service >/dev/null 2>&1 || :
systemctl restart carfish-helper.service >/dev/null 2>&1 || :
# The geo: link handler.
update-desktop-database >/dev/null 2>&1 || :

%preun
if [ "$1" = 0 ]; then
    systemctl disable --now carfish-helper.service >/dev/null 2>&1 || :
fi

%postun
if [ "$1" = 0 ]; then
    udevadm control --reload-rules >/dev/null 2>&1 || :
    systemctl daemon-reload >/dev/null 2>&1 || :
    update-desktop-database >/dev/null 2>&1 || :
    dbus-send --system --type=method_call --dest=org.freedesktop.DBus \
        / org.freedesktop.DBus.ReloadConfig >/dev/null 2>&1 || :
fi

%files
%defattr(-,root,root,-)
%{_bindir}/%{name}
%{_bindir}/%{name}-helper
%{_bindir}/%{name}-autostartd
%{_bindir}/%{name}-doom
%{_datadir}/%{name}
%{_datadir}/applications/%{name}.desktop
%{_datadir}/applications/%{name}-open-url.desktop
%{_datadir}/dbus-1/services/org.carfish.App.service
%{_datadir}/icons/hicolor/*/apps/%{name}.png
%{_datadir}/dbus-1/system.d/carfish-helper.conf
%{_datadir}/dbus-1/system-services/org.carfish.Helper.service
%{_unitdir}/carfish-helper.service
/usr/lib/systemd/user/carfish-autostart.service
/lib/udev/rules.d/999-carfish-aoa.rules
%{_datadir}/dbus-1/system.d/carfish.conf
