#---------------------------------------------------------------------------------
# Clear the implicit built in rules
#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
ifeq ($(strip $(PSL1GHT)),)
$(error "Please set PSL1GHT in your environment. export PSL1GHT=<path>")
endif

include $(PSL1GHT)/ppu_rules

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
DATA		:=	data
#---------------------------------------------------------------------------------
TARGET		:=	monochrome_ps3
BUILD		:=	build
SOURCES		:=	source
INCLUDES	:=	include third_party/bearssl/inc
SHADERS		:=	shaders

TITLE		:=	Monochrome Music Player
APPID		:=	MONO00024
CONTENTID	:=	UP0001-$(APPID)_00-0000000000000000

ICON0		:=	$(CURDIR)/pkgfiles/ICON0.PNG
PKGFILES	:=	$(CURDIR)/pkgfiles
SFOXML		:=	$(CURDIR)/sfo.xml

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------

BUILD_GIT_SHA ?= $(shell git rev-parse --short HEAD 2>/dev/null || echo nogit)
BUILD_TIME    ?= $(shell date -u +"%Y-%m-%d_%H:%M:%SZ")

CGCOMP_BIN	:=	$(or $(wildcard $(PSL1GHT)/bin/cgcomp),$(wildcard $(PS3DEV)/bin/cgcomp),cgcomp)

CFLAGS		=	-O2 -Wall -DNDEBUG -mcpu=cell -maltivec $(MACHDEP) $(INCLUDE) -I$(PORTLIBS)/include \
				-DAPP_BUILD_SHA=\"$(BUILD_GIT_SHA)\" -DAPP_BUILD_TIME=\"$(BUILD_TIME)\"
CXXFLAGS	=	$(CFLAGS)

LDFLAGS		=	$(MACHDEP) -Wl,-Map,$(notdir $@).map

#---------------------------------------------------------------------------------
# any extra libraries we wish to link with the project
#---------------------------------------------------------------------------------
LIBS	:=	-lpng -lz -lrsx -lgcm_sys -laudio -lnet -lnetctl -lsysmodule -lio -lsysutil -lrt -llv2 -lm -ljpeg

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS	:=	$(PORTLIBS)

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
					$(foreach dir,$(DATA),$(CURDIR)/$(dir)) \
					$(foreach dir,$(SHADERS),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

export BUILDDIR	:=	$(CURDIR)/$(BUILD)

#---------------------------------------------------------------------------------
# automatically build a list of object files for our project
#---------------------------------------------------------------------------------
CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
sFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))
VCGFILES	:=	$(foreach dir,$(SHADERS),$(notdir $(wildcard $(dir)/*.vcg)))
FCGFILES	:=	$(foreach dir,$(SHADERS),$(notdir $(wildcard $(dir)/*.fcg)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
	export LD	:=	$(CC)
else
	export LD	:=	$(CXX)
endif

export SHADER_OBJS := $(VCGFILES:.vcg=.vpo.o) $(FCGFILES:.fcg=.fpo.o)
export DATA_OBJS   := $(addsuffix .o,$(BINFILES))
export CODE_OBJS   := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(sFILES:.s=.o) $(SFILES:.S=.o)

export OFILES	:=	$(DATA_OBJS) $(SHADER_OBJS) $(CODE_OBJS)

#---------------------------------------------------------------------------------
# build a list of include paths
#---------------------------------------------------------------------------------
export INCLUDE	:=	$(foreach dir,$(INCLUDES), -I$(CURDIR)/$(dir)) \
					$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
					$(LIBPSL1GHT_INC) \
					-I$(CURDIR)/$(BUILD)

#---------------------------------------------------------------------------------
# build a list of library paths
#---------------------------------------------------------------------------------
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib) \
					$(LIBPSL1GHT_LIB)

export BEARSSL_DIR	:=	$(CURDIR)/third_party/bearssl
export BEARSSL_LIB	:=	$(BUILDDIR)/libbearssl.a
export BEARSSL_CFILES	:=	$(shell find $(BEARSSL_DIR)/src -name '*.c')
export BEARSSL_OBJS	:=	$(patsubst $(BEARSSL_DIR)/src/%.c,$(BUILDDIR)/bearssl/%.o,$(BEARSSL_CFILES))
export BEARSSL_CFLAGS	:=	-O2 -Wall -mcpu=cell $(MACHDEP) -DBR_64=1 -I$(BEARSSL_DIR)/inc -I$(BEARSSL_DIR)/src

export OUTPUT	:=	$(CURDIR)/$(TARGET)
.PHONY: $(BUILD) clean bin

#---------------------------------------------------------------------------------
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).self $(OUTPUT).pkg *.elf *.self *.pkg *.gnpdrm.pkg pkg/

#---------------------------------------------------------------------------------
run:
	ps3load $(OUTPUT).self

#---------------------------------------------------------------------------------
pkg:	$(BUILD) $(OUTPUT).pkg
	@rm -f $(OUTPUT).gnpdrm.pkg *.gnpdrm.pkg

#---------------------------------------------------------------------------------
else

DEPENDS	:=	$(OFILES:.o=.d)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(OUTPUT).self: $(OUTPUT).elf
$(OUTPUT).elf:	$(OFILES) $(BEARSSL_LIB)

# Ensure bin2o headers from data/ and shaders/ exist before compiling C files
$(CODE_OBJS): $(DATA_OBJS) $(SHADER_OBJS)

$(BEARSSL_LIB): $(BEARSSL_OBJS)
	@echo archiving libbearssl.a
	@$(AR) rcs $@ $^

$(BUILDDIR)/bearssl/%.o: $(BEARSSL_DIR)/src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(BEARSSL_CFLAGS) -c $< -o $@

#---------------------------------------------------------------------------------
# Rules for binary data and RSX Cg shaders (.vcg -> .vpo -> .vpo.o, .fcg -> .fpo -> .fpo.o)
#---------------------------------------------------------------------------------
%.bin.o	:	%.bin
	@echo $(notdir $<)
	@$(bin2o)

%.vpo	:	%.vcg
	@echo $(notdir $<)
	@$(CGCOMP_BIN) -v $< $@

%.fpo	:	%.fcg
	@echo $(notdir $<)
	@$(CGCOMP_BIN) -f $< $@

%.vpo.o	:	%.vpo
	@echo $(notdir $<)
	@$(bin2o)

%.fpo.o	:	%.fpo
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
