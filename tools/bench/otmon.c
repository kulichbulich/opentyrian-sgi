/*
 * otmon <log> <first frame> <last frame> <timeout s> <game pid> <X server pid>
 *
 * Follows the log of a game started with --fps. From "loaded demo" on it counts
 * the demo's frames and prints one line for the stretch between the two given
 * frames: frame rate, and CPU time per frame of the game and of the X server.
 *
 * Every run therefore measures the same frames, however fast it is, and the CPU
 * time still says something where the frame rate sits on the game's own cap.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/procfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

struct cpu { double user, sys; };

static double seconds(timespec_t t) { return t.tv_sec + t.tv_nsec / 1e9; }

static double now(void)
{
	struct timeval t;

	gettimeofday(&t, NULL);
	return t.tv_sec + t.tv_usec / 1e6;
}

static int cpu_time(int pid, struct cpu *c)
{
	char path[32];
	prusage_t usage;
	int fd, failed;

	sprintf(path, "/proc/%05d", pid);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	failed = ioctl(fd, PIOCUSAGE, &usage) < 0;
	close(fd);
	if (failed)
		return 0;

	c->user = seconds(usage.pu_utime);
	c->sys = seconds(usage.pu_stime);
	return 1;
}

int main(int argc, char **argv)
{
	int first, last, game_pid, x_pid;
	int in_demo = 0, base = -1, frames = 0, start_frames = -1;
	double timeout, begin, start_time = 0;
	struct cpu game, x, game0 = { 0, 0 }, x0 = { 0, 0 };
	long offset = 0;

	if (argc < 7)
	{
		fprintf(stderr, "usage: otmon <log> <first> <last> <timeout> <game pid> <X pid>\n");
		return 2;
	}
	first = atoi(argv[2]);
	last = atoi(argv[3]);
	timeout = atof(argv[4]);
	game_pid = atoi(argv[5]);
	x_pid = atoi(argv[6]);

	for (begin = now(); now() - begin < timeout; usleep(100000))
	{
		FILE *log = fopen(argv[1], "r");
		char line[512];

		if (log == NULL || !cpu_time(game_pid, &game) || !cpu_time(x_pid, &x))
		{
			printf("# RESULT the game is gone\n");
			return 1;
		}

		fseek(log, offset, SEEK_SET);
		while (fgets(line, sizeof line, log) != NULL && strchr(line, '\n') != NULL)
		{
			/* fps: 31.4  (avg 29.8 over 1204 frames) */
			const char *over = strstr(line, " over ");

			offset = ftell(log);
			if (strstr(line, "loaded demo") != NULL)
				in_demo = 1;
			if (over != NULL && strncmp(line, "fps:", 4) == 0)
			{
				frames = atoi(over + 6);
				if (in_demo && base < 0)
					base = frames;
			}
		}
		fclose(log);

		if (base < 0)
			continue;
		if (start_frames < 0 && frames - base >= first)
		{
			start_frames = frames;
			start_time = now();
			game0 = game;
			x0 = x;
		}
		if (start_frames >= 0 && frames - base >= last)
		{
			const int n = frames - start_frames;

			printf("# RESULT frames %d..%d fps=%.2f game_user=%.2f game_sys=%.2f x=%.2f ms/frame\n",
			       start_frames - base, frames - base, n / (now() - start_time),
			       (game.user - game0.user) * 1000 / n, (game.sys - game0.sys) * 1000 / n,
			       (x.user + x.sys - x0.user - x0.sys) * 1000 / n);
			return 0;
		}
	}

	printf("# RESULT timeout at demo frame %d\n", base < 0 ? -1 : frames - base);
	return 1;
}
