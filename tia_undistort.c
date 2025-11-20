#define PROGNAME "TIA Undistort v1.1, by Mike Saarna & Gemini 3.0 pro. 2025."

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
int PWM_MODE = 0;     // 1 = Enable 5/76 cycle PWM logic

float *samplebuffer = NULL;
long samplecount = 0;
int samplerate = 0;

// Structure for PWM Palette
typedef struct {
    float voltage;      // The effective voltage (0.0 - 1.0)
    uint8_t v0;         // AUDV0 value (0-15)
    uint8_t v1;         // AUDV1 value (0-15)
    uint8_t packed;     // (v0 << 4) | v1
} PwmEntry;

PwmEntry pwm_palette[256];

// Function Prototypes
void usage(char *programname);
int load_audio(char *filename);
int resample_audio(long new_rate);
float get_max_magnitude(float *buffer, long count);
void normalize_buffer(float *buffer, long count);
float inverse_tia_mixing(float target_y, int max_vol);
float forward_tia_mixing(float x, int max_vol);
void generate_pwm_palette();
int compare_pwm_entry(const void *a, const void *b);
PwmEntry find_closest_pwm(float target);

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
    // Note: -x does not have a colon, it is a flag.
    while ((c = getopt(argc, argv, ":i:o:m:f:r:x")) != -1)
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
        case 'x':
            PWM_MODE = 1;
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

    printf("%s\n", PROGNAME);
    printf("Processing '%s' -> '%s'\n", infilename, outfilename);
    
    if (PWM_MODE) {
        printf("Configuration: [Extended Resolution PWM]\n");
        printf("               (5/76 cycle timing, 256-entry palette)\n");
    } else {
        printf("Configuration: [Standard Linear Undistort]\n");
        printf("               Max Volume: %d\n", MAX_TIA_VOLUME);
    }

    // 1. Load Audio
    if (load_audio(infilename) != 0) {
        return 1;
    }

    // 2. Resample (if requested)
    if (TARGET_RATE > 0 && TARGET_RATE != samplerate) {
        if (resample_audio(TARGET_RATE) != 0) {
            return 1;
        }
    }

    // 3. Normalize Input
    printf("Normalizing input to maximize dynamic range...\n");
    normalize_buffer(samplebuffer, samplecount);

    // 4. Process
    float *outbuffer = calloc(samplecount, sizeof(float));
    uint8_t *rawbuffer = calloc(samplecount, sizeof(uint8_t));
    
    if (outbuffer == NULL || rawbuffer == NULL) {
        fprintf(stderr, "*** ERR: Memory allocation failed for output buffers.\n");
        return 1;
    }

    if (PWM_MODE) {
        printf(">> Executing PWM Mode (Palette Match)...\n");
        generate_pwm_palette();

        for (t = 0; t < samplecount; t++) {
            float input_sample = samplebuffer[t]; 
            float target_y = (input_sample + 1.0f) * 0.5f; // Map -1..1 to 0..1

            PwmEntry match = find_closest_pwm(target_y);

            // RAW: Packed Byte (High=V0, Low=V1)
            rawbuffer[t] = match.packed;
            
            // WAV: Packed Byte scaled to 0..1
            // This represents the Control Data (Pre-Distorted Signal)
            outbuffer[t] = (float)match.packed / 255.0f;
        }
    } 
    else {
        // Standard Mode
        printf(">> Executing Standard Mode (Analytical Inverse)...\n");
        for (t = 0; t < samplecount; t++) {
            float input_sample = samplebuffer[t]; 
            float target_y = (input_sample + 1.0f) * 0.5f;

            float x = inverse_tia_mixing(target_y, MAX_TIA_VOLUME);
            float x_norm = x / (float)MAX_TIA_VOLUME;

            outbuffer[t] = x_norm;
            
            // RAW: Scale 0..1 to 0..255
            float val = x_norm * 255.0f;
            if (val < 0.0f) val = 0.0f;
            if (val > 255.0f) val = 255.0f;
            rawbuffer[t] = (uint8_t)(roundf(val));
        }
    }

    // 5. Write Output
    if (OUT_FORMAT == FMT_WAV) {
        printf("Writing WAV file...\n");
        SF_INFO sfinfo = {
            .samplerate = samplerate,
            .channels = 1,
            .format = SF_FORMAT_WAV | SF_FORMAT_FLOAT
        };
        
        SNDFILE *outfile = sf_open(outfilename, SFM_WRITE, &sfinfo);
        if (outfile == NULL) {
            fprintf(stderr, "*** ERR: Could not open output WAV: %s\n", sf_strerror(NULL));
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
        printf("Writing RAW file...\n");
        FILE *outfile = fopen(outfilename, "wb");
        if (outfile == NULL) {
            fprintf(stderr, "*** ERR: Could not open output file '%s'\n", outfilename);
            return 1;
        }
        
        fwrite(rawbuffer, sizeof(uint8_t), samplecount, outfile);
        fclose(outfile);
    }

    printf("Done.\n");

    free(samplebuffer);
    free(outbuffer);
    free(rawbuffer);
    return 0;
}

// --- Core Logic ---

// Forward TIA Equation: y = (x/M) * ((30+M)/(30+x))
float forward_tia_mixing(float x, int max_vol)
{
    float M = (float)max_vol;
    if (x < 0) x = 0;
    if (x > M) x = M; // Clamp to max register sum

    float term1 = x / M;
    float term2 = (30.0f + M) / (30.0f + x);
    return term1 * term2;
}

// Inverse TIA Equation
float inverse_tia_mixing(float target_y, int max_vol)
{
    float M = (float)max_vol;
    float numerator = 30.0f * M * target_y;
    float denominator = 30.0f + M - (M * target_y);

    if (denominator <= 0.0001f) return M; 
    return numerator / denominator;
}

// --- PWM / Extended Mode Logic ---

int compare_pwm_entry(const void *a, const void *b) {
    PwmEntry *entryA = (PwmEntry *)a;
    PwmEntry *entryB = (PwmEntry *)b;
    if (entryA->voltage < entryB->voltage) return -1;
    if (entryA->voltage > entryB->voltage) return 1;
    return 0;
}

void generate_pwm_palette() {
    int idx = 0;
    // M=30 is used here because we are summing two voices electrically.
    int M = 30; 

    for (int v0 = 0; v0 < 16; v0++) {
        for (int v1 = 0; v1 < 16; v1++) {
            
            // Phase A: 5/76 cycles. Both voices active.
            float sum_A = (float)(v0 + v1);
            float vol_A = forward_tia_mixing(sum_A, M);

            // Phase B: 71/76 cycles. Only V0 active.
            float sum_B = (float)v0;
            float vol_B = forward_tia_mixing(sum_B, M);

            // Weighted Average
            float effective = ((5.0f * vol_A) + (71.0f * vol_B)) / 76.0f;

            pwm_palette[idx].voltage = effective;
            pwm_palette[idx].v0 = v0;
            pwm_palette[idx].v1 = v1;
            pwm_palette[idx].packed = (v0 << 4) | (v1 & 0x0F);
            idx++;
        }
    }

    // Sort the palette by voltage to allow efficient matching
    qsort(pwm_palette, 256, sizeof(PwmEntry), compare_pwm_entry);
    
    // Normalize the palette itself so the max possible volume maps to 1.0
    // This ensures our 0..1 input maps correctly to the available range.
    float max_p_vol = pwm_palette[255].voltage;
    if (max_p_vol > 0.0f) {
        for(int i=0; i<256; i++) {
            pwm_palette[i].voltage /= max_p_vol;
        }
    }
}

PwmEntry find_closest_pwm(float target) {
    int best_idx = 0;
    float min_diff = FLT_MAX;

    for (int i = 0; i < 256; i++) {
        float diff = fabsf(target - pwm_palette[i].voltage);
        if (diff < min_diff) {
            min_diff = diff;
            best_idx = i;
        }
    }
    return pwm_palette[best_idx];
}

// --- Helpers ---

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

    int error = src_simple(&src_data, SRC_SINC_BEST_QUALITY, 1);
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
    fprintf(stderr, "Usage: %s -i INPUT -o OUTPUT [options]\n", programname);
    fprintf(stderr, "  -i <file>   Input audio file (wav, ogg, etc)\n");
    fprintf(stderr, "  -o <file>   Output file\n");
    fprintf(stderr, "  -r <int>    Resample to target rate (Hz).\n");
    fprintf(stderr, "  -f <fmt>    Output format: 'raw' (default) or 'wav'.\n");
    fprintf(stderr, "  -m <int>    Max TIA Volume (15 or 30). Default 30.\n");
    fprintf(stderr, "  -x          Extended Resolution Mode (PWM 5/76 cycles).\n");
    fprintf(stderr, "              Uses AUDV0 for high nibble, AUDV1 for low.\n");
    fprintf(stderr, "              Outputs packed 8-bit byte (High=V0, Low=V1).\n");
}
