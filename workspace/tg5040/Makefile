###########################################################

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
$(error please specify PLATFORM, eg. PLATFORM=tg5040 make)
endif

###########################################################

REQUIRES_UNZIP60=other/unzip60
# ships in .tmp_update and unpacks every update
UNZIP60_COMMIT=f6389e3aafc0fc0d31209f7f2a33c4392f92342a

all: readmes

early: $(REQUIRES_UNZIP60)
	@sh ../all/cores/check-pin.sh $(CURDIR)/$(REQUIRES_UNZIP60) $(UNZIP60_COMMIT)
	cd $(REQUIRES_UNZIP60) && make -f unix/Makefile.trimuismart unzip

clean:
	test ! -d $(REQUIRES_UNZIP60) || (cd $(REQUIRES_UNZIP60) && make -f unix/Makefile.trimuismart clean)

###########################################################

$(REQUIRES_UNZIP60):
	git clone https://github.com/shauninman/unzip60.git $(REQUIRES_UNZIP60)
	cd $(REQUIRES_UNZIP60) && git checkout -q $(UNZIP60_COMMIT)

include ../all/readmes/Makefile
