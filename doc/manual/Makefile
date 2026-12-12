# xMDS user's manual: pdflatex + pstricks (through auto-pst-pdf)
#   make        -> xmds_manual.pdf (also copied to ../xMDS_manual.pdf)
#   make clean
TEX   = pdflatex -shell-escape -interaction=nonstopmode -halt-on-error
DOC   = xmds_manual

all: $(DOC).pdf

$(DOC).pdf: $(DOC).tex $(wildcard images/*.png)
	$(TEX) $(DOC).tex > /dev/null || (tail -40 $(DOC).log; exit 1)
	$(TEX) $(DOC).tex > /dev/null || (tail -40 $(DOC).log; exit 1)
	$(TEX) $(DOC).tex > /dev/null || (tail -40 $(DOC).log; exit 1)
	cp $(DOC).pdf ../xMDS_manual.pdf

clean:
	rm -f $(DOC).aux $(DOC).log $(DOC).toc $(DOC).out $(DOC)-pics.pdf \
	      $(DOC)-autopp.* $(DOC).dvi $(DOC).ps

distclean: clean
	rm -f $(DOC).pdf ../xMDS_manual.pdf

.PHONY: all clean distclean
