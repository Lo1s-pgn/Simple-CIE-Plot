# Thin forwarder: all/release call ./build.sh. Also clean and install.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
VERSION_FILE := $(ROOT)/VERSION
VERSION_TRIPLET := $(shell head -n1 "$(VERSION_FILE)" 2>/dev/null | tr -d '\r' | awk '{print $$1}')
OFX_BUNDLE_STEM := LSP_Simple_CIE_Plot_$(VERSION_TRIPLET)
DISTDIR := $(ROOT)/release
OFX_BUNDLE := $(DISTDIR)/$(OFX_BUNDLE_STEM).ofx.bundle

.PHONY: all release clean install purge cube-viewer codesign-bundle resources

all release codesign-bundle resources cube-viewer:
	@"$(ROOT)/build.sh"

clean:
	@chmod -R u+w "$(ROOT)/build" 2>/dev/null || true
	rm -rf "$(ROOT)/build"
	@if [ -d "$(DISTDIR)" ]; then \
	  chmod -R u+w "$(DISTDIR)" 2>/dev/null || true; \
	  rm -rf "$(DISTDIR)"/LSP_Simple_CIE_Plot_*.ofx.bundle 2>/dev/null || true; \
	  rm -rf "$(DISTDIR)"/LSP_CiePlot_*.ofx.bundle 2>/dev/null || true; \
	fi

ifeq ($(SUDO_USER),)
RESOLVE_OFX_CACHE_HOME := $(HOME)
else
RESOLVE_OFX_CACHE_HOME := $(shell dscl . -read /Users/$(SUDO_USER) NFSHomeDirectory 2>/dev/null | sed 's/^[^:]*: *//')
ifeq ($(RESOLVE_OFX_CACHE_HOME),)
RESOLVE_OFX_CACHE_HOME := $(HOME)
endif
endif
RESOLVE_OFX_CACHE_V2 := $(RESOLVE_OFX_CACHE_HOME)/Library/Application Support/Blackmagic Design/DaVinci Resolve/OFXPluginCacheV2.xml
RESOLVE_OFX_CACHE_V1 := $(RESOLVE_OFX_CACHE_HOME)/Library/Application Support/Blackmagic Design/DaVinci Resolve/OFXPluginCache.xml

install: all
	cp -R $(OFX_BUNDLE) /Library/OFX/Plugins
	@if [ "$(SKIP_RESOLVE_OFX_CACHE_PURGE)" != 1 ]; then \
	  $(MAKE) purge; \
	  echo "Quit Resolve if it was open, then restart."; \
	else \
	  echo "Skipped OFX cache purge (SKIP_RESOLVE_OFX_CACHE_PURGE=1)."; \
	fi
	@echo "Installed $(OFX_BUNDLE_STEM).ofx.bundle — restart your OFX host."

purge:
	@rm -f "$(RESOLVE_OFX_CACHE_V2)" "$(RESOLVE_OFX_CACHE_V1)" 2>/dev/null || true
	@echo "Purged Resolve OFX cache for $(RESOLVE_OFX_CACHE_HOME)."
