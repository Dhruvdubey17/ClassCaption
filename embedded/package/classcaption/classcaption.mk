################################################################################
#
# classcaption
#
################################################################################

CLASSCAPTION_VERSION = local
# embedded/build.sh exports the committed source tree (with whisper.cpp) here, so Buildroot never
# copies build folders or models out of the working tree.
CLASSCAPTION_SITE = $(BASE_DIR)/classcaption-src
CLASSCAPTION_SITE_METHOD = local
CLASSCAPTION_LICENSE = MIT
CLASSCAPTION_LICENSE_FILES = LICENSE
CLASSCAPTION_DEPENDENCIES = json-for-modern-cpp

# Static libraries, so the one installed binary runs without whisper.cpp's shared libraries.
# GGML_NATIVE off because the build machine is not the board. OpenMP off so the toolchain needn't
# ship libgomp; ggml then uses its own thread pool.
CLASSCAPTION_CONF_OPTS = \
	-DCLASSCAPTION_WINDOW=OFF \
	-DCLASSCAPTION_COREML=OFF \
	-DGGML_NATIVE=OFF \
	-DGGML_OPENMP=OFF \
	-DBUILD_SHARED_LIBS=OFF

$(eval $(cmake-package))
