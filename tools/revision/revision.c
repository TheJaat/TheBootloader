/*
 * Revision Utility:
 * Used as a utility to generate a revision and date
 */

// Includes
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>

// Prints usage format of this program
static void ShowSyntax(void)
{
	printf("  Syntax:\n\n"
           "    Build            :  revision build <msvc, clang>\n"
           "    Minor Release    :  revision minor <msvc, clang>\n"
           "    Major Release    :  revision major <msvc, clang>\n"
           "\n");
}

// Retrieves the next text-line from a file
int GetNextLine(FILE *handle, char **tokens, int *count)
{
	// Variables
	char buffer[512];
	char character;
	int bufindex = 0;
	int result = 0;
	int tokenindex = 0;

	// Reset
	*count = 0;
	memset(buffer, 0, sizeof(buffer));

	// Iterate entire file content
	while ((character = fgetc(handle)) != EOF) {
		// Skip newlines and line-feed
		if (character == '\r'
			|| character == '\t') {
			continue;
		}

		// Detect end of line
		if (character == '\n') {
			break;
		}

		// Store in temporary buffer
		buffer[bufindex++] = character;
	}

	// Did we reach eof?
	if (character == EOF) {
		result = 1;
	}

	// Get initial token
	char *Token = strtok(buffer, " ");

	// Iterate tokens on line
	while (Token != NULL) {
		memset(tokens[tokenindex], 0, 64);
		strcpy(tokens[tokenindex], Token);

		// Increase index and get next
		tokenindex++;
		Token = strtok(NULL, " ");
	}

	// Update count and return
	*count = tokenindex;
	return result;
}

// Use this to get next revision of the file
int GetRevision(FILE *handle, int *revision, int *minor, int *major)
{
	// Variables
	long fsize = 0;
	char **tokens;
	int tokencount;

	// read file to end
	fseek(handle, 0, SEEK_END);
	fsize = ftell(handle);

	// New file?
	if (fsize == 0) {
		*revision = 0;
		return 1;
	}

	// Otherwise parse file
	rewind(handle);

	// Init token storage
	tokens = (char**)malloc(sizeof(char*) * 24);
	for (int i = 0; i < 24; i++)
		tokens[i] = (char*)malloc(64);

	// Iterate data
	while (1) {
		int result = GetNextLine(handle, tokens, &tokencount);
		if (tokencount >= 3) {
			if (!strcmp(tokens[0], "#define")
				&& !strcmp(tokens[1], "REVISION_BUILD")) {
				*revision = atoi(tokens[2]);
            }
            if (!strcmp(tokens[0], "#define")
                && !strcmp(tokens[1], "REVISION_MINOR")) {
                *minor = atoi(tokens[2]);
            }
            if (!strcmp(tokens[0], "#define")
                && !strcmp(tokens[1], "REVISION_MAJOR")) {
                *major = atoi(tokens[2]);
            }
        }
        
        if (result == 1) {
            break;
        }
	}

	// Cleanup
	for (int i = 0; i < 24; i++) {
		free(tokens[i]);
	}
	free(tokens);

	// Done
	return 1;
}

// main
int main(int argc, char *argv[])
{
	// Variables
	FILE *out = NULL;
	time_t DateTime;
	struct tm *DateTimeInfo;
	char buffer[64];
	int revision = 0, minor = 0, major = 0;

	// Print header
	printf("TheBootloader Versioning Utility for the TheJat\n"
           "...\n\n");

	// Validate the number of arguments
	// format: revision $(cmd) $(arg)
	if (argc != 3) {
		ShowSyntax();
		return 1;
	}
    // A reproducible build (TheTaaJ repro-1): SOURCE_DATE_EPOCH, the
    // commit's time in seconds since 1970, set by TheTaaJ's Makefile,
    // is the date and time written (in UTC), and "build" does not count
    // up - the counter is the committed one. Otherwise two builds of
    // the same commit gave two stage2.bin, their date, time and count
    // printed at boot.
    const char *epoch = getenv("SOURCE_DATE_EPOCH");
    int reproducible = 0;
    if (epoch && *epoch) {
        char *end;
        errno = 0;
        long long seconds = strtoll(epoch, &end, 10);
        if (errno || *end || seconds < 0) {
            printf("SOURCE_DATE_EPOCH is not a number of seconds: %s\n", epoch);
            return 1;
        }
        DateTime = (time_t)seconds;
        reproducible = 1;
    }

	// Create the output file
	printf("opening existing file for parsing...\n");
	out = fopen("headers/revision.h", "r");
	if (!out) {
		goto SkipParse;
	}

	// Get the next revision for generation
	printf("extracting revision...\n");
	GetRevision(out, &revision, &minor, &major);

	// Close and cleanup
SkipParse:
	if (out) {
	    fflush(out);
	    fclose(out);
	}


    // Increase revision?
    if (!strcmp(argv[1], "build") && !reproducible) {
        revision++;
    }

    // Increase revision?
    if (!strcmp(argv[1], "minor")) {
        minor++;
    }

    // Increase revision?
    if (!strcmp(argv[1], "major")) {
        major++;
    }

	// The file's text, written only if it differs from what is there
	// (TheTaaJ selfbuild-7): with SOURCE_DATE_EPOCH the text is the same
	// for every build of one commit, and a file rewritten unchanged
	// would look new to make. So stage 2's print.c, which prints it, can
	// depend on revision.h again (src/boot/stage2/Makefile) - it did not,
	// and a stage2.bin built at one commit kept that commit's time after
	// the next, unlike a fresh build of the same commit.
	char text[1024], old[1024];
	int length = 0;
	printf("generating bootloader revision file...\n");
	length += snprintf(text + length, sizeof text - length,
	    "/* Automatically generated revision file, do not change contents.\n"
	    " * Provides a time, date and description of the current build. */\n"
	    "#ifndef _REVISION_H_\n"
	    "#define _REVISION_H_\n\n");

	// Print out time and date
	if (!reproducible) {
		DateTime = time(NULL);
		DateTimeInfo = localtime(&DateTime);
	} else {
		DateTimeInfo = gmtime(&DateTime);
	}
	strftime(&buffer[0], 64, "%d %B %Y", DateTimeInfo);
	length += snprintf(text + length, sizeof text - length, "#define BUILD_DATE \"%s\"\n", &buffer[0]);
	strftime(&buffer[0], 64, "%H:%M:%S", DateTimeInfo);
	length += snprintf(text + length, sizeof text - length, "#define BUILD_TIME \"%s\"\n\n", &buffer[0]);
	length += snprintf(text + length, sizeof text - length, "#define BUILD_SYSTEM \"%s\"\n", argv[2]);

	// Print out revision
	length += snprintf(text + length, sizeof text - length,
	    "#define REVISION_MAJOR %i\n#define REVISION_MINOR %i\n#define REVISION_BUILD %i\n\n", major, minor, revision);

	// End
	length += snprintf(text + length, sizeof text - length, "#endif //!_REVISION_H_\n");
	if (length >= (int)sizeof text) {
		printf("the revision file's text is too long\n");
		return 1;
	}

	out = fopen("headers/revision.h", "r");
	if (out) {
		size_t have = fread(old, 1, sizeof old, out);
		fclose(out);
		if (have == (size_t)length && memcmp(old, text, have) == 0) {
			printf("headers/revision.h is unchanged\n");
			return 0;
		}
	}
	out = fopen("headers/revision.h", "w");
	if (out == NULL) {
		printf("headers/revision.h cannot be written\n");
		return 1;
	}
	if (fwrite(text, 1, length, out) != (size_t)length) {
		fclose(out);
		return 1;
	}

	// Close and cleanup
	printf("cleaning up...\n");
	fflush(out);
	return fclose(out);
}

