# Lube Post (lpost) - 100% Postman Public Feature Recreation in Lube + Pure C99
VERSION  := 0.1.1
LUBE_DIR ?= /Volumes/1tb_External/dev/lube
LUBE      = $(LUBE_DIR)/lube$(EXE)
CC       ?= cc
CFLAGS   ?= -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter

APP_BUNDLE ?= /Applications/Lube Post.app
LSREGISTER := /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
REQ_PLUGINS := fs net sys lpost_os

UNAME := $(shell uname -s 2>/dev/null)
ARCH  := $(shell uname -m 2>/dev/null)
EXE   :=
ifeq ($(UNAME),Darwin)
  CFLAGS       += -fblocks
  PLUGIN_EXT   := .dylib
  PLUGIN_FLAGS := -dynamiclib -Wl,-undefined,dynamic_lookup
  OS_LIBS      := -framework AppKit -framework WebKit -framework Foundation -framework JavaScriptCore -lcurl
else ifneq (,$(filter MINGW% MSYS% CYGWIN%,$(UNAME)))
  EXE          := .exe
  PLUGIN_EXT   := .dll
  PLUGIN_FLAGS := -shared -static-libgcc
  OS_LIBS      := -lcurl -lcrypto -lpthread -lws2_32
else
  PLUGIN_EXT   := .so
  PLUGIN_FLAGS := -shared -fPIC
  OS_LIBS      := -lcurl -lcrypto -lpthread -lm
endif

.PHONY: all plugin sync-plugins build app dist install uninstall hot clean

all: plugin sync-plugins build

plugins:
	mkdir -p plugins

sync-plugins: | plugins
	@for name in fs net sys; do \
		if [ -f "$(LUBE_DIR)/plugins/$${name}$(PLUGIN_EXT)" ]; then \
			cp -f "$(LUBE_DIR)/plugins/$${name}$(PLUGIN_EXT)" plugins/; \
		fi; \
	done

plugin: plugins/lpost_os$(PLUGIN_EXT)

plugins/lpost_os$(PLUGIN_EXT): src/c/lpost_os.c | plugins
	$(CC) $(CFLAGS) $(PLUGIN_FLAGS) -I$(LUBE_DIR)/src -o $@ $< $(OS_LIBS)

build: plugin sync-plugins
	rm -rf .build_plugins && mkdir -p .build_plugins
	cp -f plugins/*$(PLUGIN_EXT) .build_plugins/
	rm -f plugins/lpost_os$(PLUGIN_EXT)
	LUBE_PLUGINS=".build_plugins" LUBE_SRC="$(LUBE_DIR)/src" $(LUBE) --build --small src/main.lube -o lpost$(EXE)
	cp -f .build_plugins/lpost_os$(PLUGIN_EXT) plugins/
	rm -rf .build_plugins
	chmod +x lpost$(EXE)

app: build
ifeq ($(UNAME),Darwin)
	rm -rf "$(APP_BUNDLE)"
	mkdir -p "$(APP_BUNDLE)/Contents/MacOS"
	mkdir -p "$(APP_BUNDLE)/Contents/lib/lube/plugins"
	mkdir -p "$(APP_BUNDLE)/Contents/Resources/app/bin"
	cp -f lpost "$(APP_BUNDLE)/Contents/MacOS/LubePost"
	chmod +x "$(APP_BUNDLE)/Contents/MacOS/LubePost"
	@for name in $(REQ_PLUGINS); do \
		cp -f "plugins/$${name}$(PLUGIN_EXT)" "$(APP_BUNDLE)/Contents/lib/lube/plugins/"; \
	done
	if [ -f resources/LubePost.icns ]; then cp -f resources/LubePost.icns "$(APP_BUNDLE)/Contents/Resources/LubePost.icns"; fi
	rsync -a --delete ui "$(APP_BUNDLE)/Contents/Resources/app/"
	if [ -d resources ]; then rsync -a --delete --exclude='*.icns' resources "$(APP_BUNDLE)/Contents/Resources/app/" && ln -sf ../../LubePost.icns "$(APP_BUNDLE)/Contents/Resources/app/resources/LubePost.icns"; fi
	@printf '%s\n' \
		'#!/bin/sh' \
		'set -e' \
		'SELF="$$0"' \
		'if [ -L "$$SELF" ]; then SELF="$$(readlink "$$SELF")"; fi' \
		'BIN_DIR="$$(CDPATH= cd -- "$$(dirname -- "$$SELF")" && pwd)"' \
		'APP_RES="$$(CDPATH= cd -- "$$BIN_DIR/.." && pwd)"' \
		'APP_BIN="$$(CDPATH= cd -- "$$APP_RES/../../MacOS" && pwd)/LubePost"' \
		'if [ -z "$$LPOST_HOME_APP" ]; then' \
		'  export LPOST_HOME_APP="$$APP_RES"' \
		'fi' \
		'SYNC=0' \
		'for arg in "$$@"; do' \
		'  case "$$arg" in' \
		'    run|mock|import|export|curl|-v|--version|-h|--help|-s|--status|--dev|--hot|--web)' \
		'      SYNC=1 ;;' \
		'  esac' \
		'done' \
		'if [ "$$SYNC" = "1" ]; then' \
		'  exec "$$APP_BIN" "$$@"' \
		'fi' \
		'nohup "$$APP_BIN" "$$@" </dev/null >/dev/null 2>&1 &' \
		'exit 0' \
		> "$(APP_BUNDLE)/Contents/Resources/app/bin/lpost"
	chmod +x "$(APP_BUNDLE)/Contents/Resources/app/bin/lpost"
	@printf '%s\n' \
		'<?xml version="1.0" encoding="UTF-8"?>' \
		'<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
		'<plist version="1.0">' \
		'<dict>' \
		'  <key>CFBundleDevelopmentRegion</key><string>en</string>' \
		'  <key>CFBundleDisplayName</key><string>Lube Post</string>' \
		'  <key>CFBundleName</key><string>Lube Post</string>' \
		'  <key>CFBundleExecutable</key><string>LubePost</string>' \
		'  <key>CFBundleIconFile</key><string>LubePost</string>' \
		'  <key>CFBundleIdentifier</key><string>dev.lube.post</string>' \
		'  <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>' \
		'  <key>CFBundlePackageType</key><string>APPL</string>' \
		'  <key>CFBundleShortVersionString</key><string>$(VERSION)</string>' \
		'  <key>CFBundleVersion</key><string>$(VERSION)</string>' \
		'  <key>LSMinimumSystemVersion</key><string>12.0</string>' \
		'  <key>NSHighResolutionCapable</key><true/>' \
		'  <key>NSSupportsAutomaticGraphicsSwitching</key><true/>' \
		'  <key>NSAppTransportSecurity</key><dict><key>NSAllowsArbitraryLoads</key><true/></dict>' \
		'  <key>NSRemovableVolumesUsageDescription</key><string>Lube Post accesses API collections and files stored on external and removable volumes.</string>' \
		'  <key>NSNetworkVolumesUsageDescription</key><string>Lube Post accesses API collections and files stored on network volumes.</string>' \
		'  <key>NSDesktopFolderUsageDescription</key><string>Lube Post accesses API collections and request files on your Desktop.</string>' \
		'  <key>NSDocumentsFolderUsageDescription</key><string>Lube Post accesses API collections and request files in your Documents folder.</string>' \
		'  <key>NSDownloadsFolderUsageDescription</key><string>Lube Post accesses API collections and request files in your Downloads folder.</string>' \
		'  <key>CFBundleDocumentTypes</key>' \
		'  <array>' \
		'    <dict>' \
		'      <key>CFBundleTypeName</key><string>API Collection &amp; OpenAPI Document</string>' \
		'      <key>CFBundleTypeRole</key><string>Editor</string>' \
		'      <key>LSHandlerRank</key><string>Alternate</string>' \
		'      <key>LSItemContentTypes</key>' \
		'      <array>' \
		'        <string>public.json</string>' \
		'        <string>public.yaml</string>' \
		'      </array>' \
		'    </dict>' \
		'  </array>' \
		'  <key>CFBundleURLTypes</key>' \
		'  <array>' \
		'    <dict>' \
		'      <key>CFBundleURLName</key><string>Lube Post URL</string>' \
		'      <key>CFBundleURLSchemes</key><array><string>lpost</string></array>' \
		'    </dict>' \
		'  </array>' \
		'</dict>' \
		'</plist>' \
		> "$(APP_BUNDLE)/Contents/Info.plist"
	@codesign --force --sign - "$(APP_BUNDLE)/Contents/lib/lube/plugins/"*$(PLUGIN_EXT)
	@codesign --force --deep --sign - --identifier dev.lube.post "$(APP_BUNDLE)"
	touch "$(APP_BUNDLE)"
	@if [ -x "$(LSREGISTER)" ]; then "$(LSREGISTER)" -f "$(APP_BUNDLE)" >/dev/null 2>&1 || true; fi
endif

install: build app
	@mkdir -p "$(HOME)/.local/bin"
	ln -sf "$(APP_BUNDLE)/Contents/Resources/app/bin/lpost" "$(HOME)/.local/bin/lpost"
	@if [ -d "$(HOME)/.lube/bin" ] && [ -w "$(HOME)/.lube/bin" ]; then \
		ln -sf "$(APP_BUNDLE)/Contents/Resources/app/bin/lpost" "$(HOME)/.lube/bin/lpost"; \
		echo "Installed lpost -> $(HOME)/.lube/bin/lpost"; \
	fi
	@if [ -d "/opt/homebrew/bin" ] && [ -w "/opt/homebrew/bin" ]; then \
		ln -sf "$(APP_BUNDLE)/Contents/Resources/app/bin/lpost" "/opt/homebrew/bin/lpost"; \
		echo "Installed lpost -> /opt/homebrew/bin/lpost"; \
	fi
	@echo "Installed lpost -> $(HOME)/.local/bin/lpost"
	@echo "Installed macOS app -> $(APP_BUNDLE)"

dist: app
	mkdir -p dist
	rm -rf /tmp/lpost_dmg_stage /tmp/lpost_tar_stage
	mkdir -p /tmp/lpost_dmg_stage "/tmp/lpost_tar_stage/lpost-$(VERSION)-macos-$(ARCH)/plugins"
	cp -R "$(APP_BUNDLE)" /tmp/lpost_dmg_stage/
	ln -s /Applications /tmp/lpost_dmg_stage/Applications
	hdiutil create -volname "Lube Post" -srcfolder /tmp/lpost_dmg_stage -ov -format UDZO "dist/LubePost-$(VERSION)-macos-$(ARCH).dmg" >/dev/null
	cp -f lpost "/tmp/lpost_tar_stage/lpost-$(VERSION)-macos-$(ARCH)/"
	@for name in $(REQ_PLUGINS); do \
		cp -f "plugins/$${name}$(PLUGIN_EXT)" "/tmp/lpost_tar_stage/lpost-$(VERSION)-macos-$(ARCH)/plugins/"; \
	done
	cp -R ui resources README.md "/tmp/lpost_tar_stage/lpost-$(VERSION)-macos-$(ARCH)/"
	tar -C /tmp/lpost_tar_stage -czf "dist/lpost-$(VERSION)-macos-$(ARCH).tar.gz" "lpost-$(VERSION)-macos-$(ARCH)"
	cd dist && shasum -a 256 "LubePost-$(VERSION)-macos-$(ARCH).dmg" "lpost-$(VERSION)-macos-$(ARCH).tar.gz" > SHA256SUMS.txt
	rm -rf /tmp/lpost_dmg_stage /tmp/lpost_tar_stage

uninstall:
	rm -f "/opt/homebrew/bin/lpost" "$(HOME)/.local/bin/lpost" "$(HOME)/.lube/bin/lpost"
	rm -rf "$(APP_BUNDLE)"

hot: plugin sync-plugins
	LUBE_PLUGINS="$(CURDIR)/plugins:$(LUBE_DIR)/plugins" $(LUBE) --hot src/main.lube --dev

clean:
	rm -rf plugins/*$(PLUGIN_EXT) lpost dist
