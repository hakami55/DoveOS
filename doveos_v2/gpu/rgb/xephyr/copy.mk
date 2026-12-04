include Makefile
EDGE?=$(error Run build-server.sh, which sets EDGE)
$(EDGE)/glamor_copy.o: $(EDGE)/glamor_copy.c
	$(COMPILE) -I$(srcdir) -c $< -o $@
