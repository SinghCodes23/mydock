Name:           mydock
Version:        1.2.0
Release:        1%{?dist}
Summary:        Floating top-edge dynamic notch for Linux desktops

License:        MIT
URL:            https://github.com/SinghCodes23/mydock
Source0:        %{url}/archive/refs/tags/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.20
BuildRequires:  ninja-build
BuildRequires:  gcc
BuildRequires:  gcc-c++
BuildRequires:  pkgconfig(gtk4)
BuildRequires:  pkgconfig(libcurl)
%if 0%{?fedora}
BuildRequires:  pkgconfig(gtk4-layer-shell-0)
%endif

Recommends:     gtk4-layer-shell
Recommends:     wireplumber
Recommends:     NetworkManager
Recommends:     bluez

%description
mydock is a native C++20 and GTK4 floating top-edge notch for Linux desktops.
It provides MPRIS2 media playback with synced lyrics, a file drop shelf with
ZIP archiving, clipboard history with pinning, a timer/stopwatch/focus suite,
a quick launcher with calculator and unit conversions, desktop notification
previews, and system controls.

%prep
%autosetup -n %{name}-%{version}

%build
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=%{_prefix} \
  -DMYDOCK_BUILD_GUI=ON
cmake --build build

%check
ctest --test-dir build --output-on-failure

%install
DESTDIR=%{buildroot} cmake --install build

%post
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q %{_datadir}/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f %{_datadir}/icons/hicolor || true
fi

%postun
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q %{_datadir}/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f %{_datadir}/icons/hicolor || true
fi

%files
%license %{_datadir}/licenses/%{name}/LICENSE
%{_bindir}/mydock
%{_bindir}/mydock-control
%{_datadir}/applications/mydock.desktop
%{_datadir}/applications/mydock-control.desktop
%{_datadir}/metainfo/io.github.singhcodes23.mydock.metainfo.xml
%{_datadir}/icons/hicolor/512x512@2/apps/mydock.png
%{_mandir}/man1/mydock.1*

%changelog
* Sat Dec 19 2026 Mancirat Singh <singhcodes23@users.noreply.github.com> - 1.2.0-1
- Initial native Linux GTK4 release
