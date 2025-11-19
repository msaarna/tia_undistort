#define PROGNAME "TIA Undistort v1.0, by Mike Saarna and Gemini 3. 2025."

#include <stdio.h>
#include <stdlib.h>
#include <sndfile.h>
#include <math.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <float.h>
#include <samplerate.h>

// Defaults
int MAX_TIA_VOLUME = 30; 
enum OutputFormat { FMT_RAW, FMT_WAV };
int OUT_FORMAT = FMT_RAW;
long TARGET_RATE = 0; // 0 = Keep original

float *samplebuffer = NULL;
long samplecount = 0;
int samplerate = 0;

// Function Prototypes
void usage(char *programname);
int load_audio(char *filename);
int resample_audio(long new_rate);
float get_max_magnitude(float *buffer, long count);
void normalize_buffer(float *buffer, long count);
float inverse_tia_mixing(float target_y, int max_vol);

int main(int argc, char **argv)
{
    int c;
    long t;
    extern char *optarg;
    extern int optind, optopt;
    int errflg = 0;

    char *infilename = NULL;
    char *outfilename = NULL;

    // Parse Arguments
    while ((c = getopt(argc, argv, ":i:o:m:f:r:")) != -1)
    {
        switch (c)
        {
        case 'i':
            infilename = optarg;
            break;
        case 'o':
            outfilename = optarg;
            break;
        case 'm':
            MAX_TIA_VOLUME = atoi(optarg);
            break;
        case 'r':
            TARGET_RATE = atol(optarg);
            break;
        case 'f':
            if (strcmp(optarg, "wav") == 0 || strcmp(optarg, "WAV") == 0)
                OUT_FORMAT = FMT_WAV;
            else if (strcmp(optarg, "raw") == 0 || strcmp(optarg, "RAW") == 0)
                OUT_FORMAT = FMT_RAW;
            else {
                fprintf(stderr, "*** ERR: Invalid format '%s'. Use 'raw' or 'wav'.\n", optarg);
                errflg++;
            }
            break;
        case ':':
            fprintf(stderr, "*** ERR: option -%c requires an operand\n", optopt);
            errflg++;
            break;
        case '?':
            fprintf(stderr, "*** ERR: unrecognised option \"-%c\"\n", optopt);
            errflg++;
            break;
        }
    }

    if (errflg) {
        usage(argv[0]);
        return 1;
    }

    if (infilename == NULL || outfilename == NULL) {
        fprintf(stderr, "*** ERR: Input (-i) and Output (-o) files are required.\n");
        usage(argv[0]);
        return 1;
    }

    if (MAX_TIA_VOLUME <= 0) {
        fprintf(stderr, "*** ERR: Max volume must be > 0.\n");
        return 1;
    }

    printf("Processing '%s' -> '%s'\n", infilename, outfilename);
    printf("Target TIA Max Volume: %d\n", MAX_TIA_VOLUME);
    printf("Output Format: %s\n", (OUT_FORMAT == FMT_WAV) ? "WAV (Float)" : "RAW (Unsigned 8-bit)");

    // 1. Load Audio
    if (load_audio(infilename) != 0) {
        return 1;
    }

    // 2. Resample (if requested)
    // We do this BEFORE normalization, as resampling acts as a filter and changes peak levels.
    if (TARGET_RATE > 0 && TARGET_RATE != samplerate) {
        if (resample_audio(TARGET_RATE) != 0) {
            return 1;
        }
    }

    // 3. Normalize Input
    // We must normalize to 0dB to ensure the math maps correctly to the full TIA range.
    printf("Normalizing input to maximize dynamic range...\n");
    normalize_buffer(samplebuffer, samplecount);

    // 4. Process (Undistort)
    printf("Applying inverse TIA mixing curve...\n");
    
    float *outbuffer = calloc(samplecount, sizeof(float));
    if (outbuffer == NULL) {
        fprintf(stderr, "*** ERR: Memory allocation failed for output buffer.\n");
        free(samplebuffer);
        return 1;
    }

    for (t = 0; t < samplecount; t++) {
        float input_sample = samplebuffer[t]; // -1.0 to 1.0
        
        // Convert Bipolar (-1..1) to Unipolar Target (0..1)
        float target_y = (input_sample + 1.0f) * 0.5f;

        // Calculate the required Register Value (x) to achieve Target (y)
        // Result x is in range 0..MAX_TIA_VOLUME
        float x = inverse_tia_mixing(target_y, MAX_TIA_VOLUME);

        // Normalize x back to 0..1 range for output scaling
        float x_norm = x / (float)MAX_TIA_VOLUME;

        outbuffer[t] = x_norm;
    }

    // 5. Write Output
    if (OUT_FORMAT == FMT_WAV) {
        SF_INFO sfinfo = {
            .samplerate = samplerate,
            .channels = 1,
            .format = SF_FORMAT_WAV | SF_FORMAT_FLOAT
        };
        
        SNDFILE *outfile = sf_open(outfilename, SFM_WRITE, &sfinfo);
        if (outfile == NULL) {
            fprintf(stderr, "*** ERR: Could not open output WAV: %s\n", sf_strerror(NULL));
            free(samplebuffer);
            free(outbuffer);
            return 1;
        }

        // Convert 0..1 unipolar back to -1..1 bipolar for WAV compatibility
        for (t = 0; t < samplecount; t++) {
            outbuffer[t] = (outbuffer[t] * 2.0f) - 1.0f;
        }

        sf_writef_float(outfile, outbuffer, samplecount);
        sf_close(outfile);
    } 
    else {
        // RAW Output (Unsigned 8-bit)
        FILE *outfile = fopen(outfilename, "wb");
        if (outfile == NULL) {
            fprintf(stderr, "*** ERR: Could not open output file '%s'\n", outfilename);
            free(samplebuffer);
            free(outbuffer);
            return 1;
        }

        uint8_t *raw_buf = calloc(samplecount, sizeof(uint8_t));
        if (raw_buf == NULL) {
             fprintf(stderr, "*** ERR: Memory allocation failed for RAW buffer.\n");
             fclose(outfile);
             free(samplebuffer);
             free(outbuffer);
             return 1;
        }

        for (t = 0; t < samplecount; t++) {
            // Scale 0..1 to 0..255
            float val = outbuffer[t] * 255.0f;
            if (val < 0.0f) val = 0.0f;
            if (val > 255.0f) val = 255.0f;
            raw_buf[t] = (uint8_t)(roundf(val));
        }
        
        fwrite(raw_buf, sizeof(uint8_t), samplecount, outfile);
        free(raw_buf);
        fclose(outfile);
    }

    printf("Done.\n");

    free(samplebuffer);
    free(outbuffer);
    return 0;
}

float inverse_tia_mixing(float target_y, int max_vol)
{
    /*
       The TIA mixing formula is:
       y = (x / M) * ( (30 + M) / (30 + x) )
       
       Where:
       y = Target Output Volume (0..1)
       x = Register Value (0..M)
       M = Max Volume (15 or 30)
       30 = TIA constant impedance factor

       Solving for x:
       x = (30 * M * y) / (30 + M - (M * y))
    */
    
    float M = (float)max_vol;
    float numerator = 30.0f * M * target_y;
    float denominator = 30.0f + M - (M * target_y);

    // Safety check to prevent div/0
    if (denominator <= 0.0001f) return M; 

    return numerator / denominator;
}

void normalize_buffer(float *buffer, long count)
{
    float max_mag = get_max_magnitude(buffer, count);
    if (max_mag > 0.0f) {
        float scaler = 1.0f / max_mag;
        for (long i = 0; i < count; i++) {
            buffer[i] *= scaler;
        }
    }
}

float get_max_magnitude(float *buffer, long count)
{
    float max = 0.0f;
    for (long i = 0; i < count; i++) {
        if (fabsf(buffer[i]) > max) {
            max = fabsf(buffer[i]);
        }
    }
    return max;
}

int load_audio(char *filename)
{
    SF_INFO sndInfo;
    SNDFILE *sndFile;
    
    sndFile = sf_open(filename, SFM_READ, &sndInfo);
    if (sndFile == NULL) {
        fprintf(stderr, "*** ERR: Error reading file '%s': %s\n", filename, sf_strerror(sndFile));
        return 1;
    }

    samplerate = sndInfo.samplerate;
    samplecount = sndInfo.frames;
    int channels = sndInfo.channels;

    float *temp_buffer = calloc(samplecount * channels, sizeof(float));
    if (temp_buffer == NULL) {
        fprintf(stderr, "*** ERR: Out of memory loading file.\n");
        sf_close(sndFile);
        return 1;
    }

    sf_readf_float(sndFile, temp_buffer, samplecount);
    sf_close(sndFile);

    // Extract mono channel (left) if stereo
    samplebuffer = calloc(samplecount, sizeof(float));
    if (samplebuffer == NULL) {
        fprintf(stderr, "*** ERR: Out of memory allocating mono buffer.\n");
        free(temp_buffer);
        return 1;
    }

    for (long i = 0; i < samplecount; i++) {
        samplebuffer[i] = temp_buffer[i * channels];
    }

    free(temp_buffer);
    return 0;
}

int resample_audio(long new_rate)
{
    if (samplebuffer == NULL) return 1;

    printf("Resampling from %d Hz to %ld Hz (High Quality)...\n", samplerate, new_rate);

    double ratio = (double)new_rate / (double)samplerate;
    long new_count = (long)(samplecount * ratio);

    float *new_buffer = calloc(new_count, sizeof(float));
    if (new_buffer == NULL) {
        fprintf(stderr, "*** ERR: Out of memory for resampling.\n");
        return 1;
    }

    SRC_DATA src_data;
    src_data.data_in = samplebuffer;
    src_data.data_out = new_buffer;
    src_data.input_frames = samplecount;
    src_data.output_frames = new_count;
    src_data.src_ratio = ratio;

    int error = src_simple(&src_data, SRC_SINC_MEDIUM_QUALITY, 1);
    if (error) {
        fprintf(stderr, "*** ERR: Resampling failed: %s\n", src_strerror(error));
        free(new_buffer);
        return 1;
    }

    free(samplebuffer);
    samplebuffer = new_buffer;
    samplecount = src_data.output_frames_gen;
    samplerate = (int)new_rate;

    return 0;
}

void usage(char *programname)
{
    fprintf(stderr, "%s\n", PROGNAME);
    fprintf(stderr, "Usage: %s -i INPUT -o OUTPUT [-r RATE] [-m MAXVOL] [-f FORMAT]\n", programname);
    fprintf(stderr, "  -i <file>   Input audio file (wav, ogg, etc)\n");
    fprintf(stderr, "  -o <file>   Output file\n");
    fprintf(stderr, "  -r <int>    Resample to target rate (Hz). Filters > Nyquist.\n");
    fprintf(stderr, "  -m <int>    Max TIA Volume (15 or 30). Default 30.\n");
    fprintf(stderr, "  -f <fmt>    Output format: 'raw' (default) or 'wav'.\n");
    fprintf(stderr, "              'raw' outputs unsigned 8-bit (0-255).\n");
    fprintf(stderr, "              'wav' outputs 32-bit float WAV.\n");
}
