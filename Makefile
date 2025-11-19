# The cleanym generic makefile

CC     = gcc
LIBS   = -lsndfile -lsamplerate -lm
DEBUG  = -Wall -g
 
all: tia_undistort
 
tia_undistort:	tia_undistort.c
	$(CC) tia_undistort.c $(DEBUG) $(LIBS) -o tia_undistort

clean:
	rm -f *.o tia_undistort

