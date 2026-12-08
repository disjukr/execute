typedef long long Time;
typedef unsigned Dword;
typedef unsigned char Boolean;
typedef struct {
    short year, month, day, hour, minute, second, millis, weekday;
} Fields;
_Static_assert(sizeof(Fields) == 16, "Win64 TIME_FIELDS layout");

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void) RtlTimeToTimeFields(const Time *, Fields *);
IMPORT(Boolean) RtlTimeFieldsToTime(const Fields *, Time *);
IMPORT(void) RtlTimeToElapsedTimeFields(const Time *, Fields *);
IMPORT(Boolean) RtlTimeToSecondsSince1970(const Time *, Dword *);
IMPORT(Boolean) RtlTimeToSecondsSince1980(const Time *, Dword *);
IMPORT(void) RtlSecondsSince1970ToTime(Dword, Time *);
IMPORT(void) RtlSecondsSince1980ToTime(Dword, Time *);
IMPORT(void) ExitProcess(unsigned);

#define TICKS_PER_SECOND 10000000ll
#define EPOCH_1970 116444736000000000ll
#define EPOCH_1980 119600064000000000ll
#define GUARD 0x12345678u

static int same_fields(const Fields *a, const Fields *b)
{
    return a->year == b->year && a->month == b->month && a->day == b->day &&
           a->hour == b->hour && a->minute == b->minute && a->second == b->second &&
           a->millis == b->millis && a->weekday == b->weekday;
}

void start(void)
{
    static const struct { Time expected; Fields fields; } samples[] = {
        {0,                   {1601,1,1,0,0,0,0,1}},
        {EPOCH_1970,          {1970,1,1,0,0,0,0,4}},
        {EPOCH_1980,          {1980,1,1,0,0,0,0,2}},
        {125963423999990000ll,{2000,2,29,23,59,59,999,2}},
        {94405824000000000ll, {1900,3,1,0,0,0,0,4}},
        {157520160000000000ll,{2100,3,1,0,0,0,0,1}},
        {134411769930870000ll,{2026,12,8,4,16,33,87,2}},
    };
    Fields fields;
    Time time;
    Dword seconds;
    for (unsigned i=0; i<sizeof(samples)/sizeof(samples[0]); ++i) {
        time = -1;
        if (!RtlTimeFieldsToTime(&samples[i].fields, &time) || time != samples[i].expected)
            ExitProcess(1+i);
        time += 9999; /* 100 ns ticks below one millisecond must be discarded. */
        RtlTimeToTimeFields(&time, &fields);
        if (!same_fields(&samples[i].fields, &fields)) ExitProcess(10+i);
    }

    static const Fields invalid[] = {
        {1600,12,31,0,0,0,0,0}, {2000,13,1,0,0,0,0,0},
        {2000,2,30,0,0,0,0,0}, {2000,2,29,24,0,0,0,0},
        {2000,2,29,23,59,60,0,0}, {2000,2,29,0,0,0,1000,0},
    };
    for (unsigned i=0; i<sizeof(invalid)/sizeof(invalid[0]); ++i) {
        time = -1;
        if (RtlTimeFieldsToTime(&invalid[i], &time) || time != -1) ExitProcess(20+i);
    }

    RtlSecondsSince1970ToTime(0, &time);
    time += TICKS_PER_SECOND-1;
    if (time != EPOCH_1970+TICKS_PER_SECOND-1 ||
        !RtlTimeToSecondsSince1970(&time, &seconds) || seconds != 0) ExitProcess(30);
    RtlSecondsSince1980ToTime(1, &time);
    if (time != EPOCH_1980+TICKS_PER_SECOND ||
        !RtlTimeToSecondsSince1980(&time, &seconds) || seconds != 1) ExitProcess(31);
    RtlSecondsSince1970ToTime(0xffffffffu, &time);
    if (time != EPOCH_1970 + 0xffffffffll*TICKS_PER_SECOND ||
        !RtlTimeToSecondsSince1970(&time, &seconds) || seconds != 0xffffffffu) ExitProcess(32);
    time += TICKS_PER_SECOND;
    seconds = GUARD;
    if (RtlTimeToSecondsSince1970(&time, &seconds) || seconds != GUARD) ExitProcess(33);
    RtlSecondsSince1980ToTime(0xffffffffu, &time);
    if (time != EPOCH_1980 + 0xffffffffll*TICKS_PER_SECOND ||
        !RtlTimeToSecondsSince1980(&time, &seconds) || seconds != 0xffffffffu) ExitProcess(34);
    time += TICKS_PER_SECOND;
    seconds = GUARD;
    if (RtlTimeToSecondsSince1980(&time, &seconds) || seconds != GUARD) ExitProcess(35);
    time = EPOCH_1970-1;
    if (RtlTimeToSecondsSince1970(&time, &seconds) || seconds != GUARD) ExitProcess(36);
    time = EPOCH_1980-1;
    if (RtlTimeToSecondsSince1980(&time, &seconds) || seconds != GUARD) ExitProcess(37);

    fields.weekday = 55; /* The elapsed representation does not set weekday. */
    time = (2*86400ll + 3*3600 + 4*60 + 5)*TICKS_PER_SECOND + 6789999;
    RtlTimeToElapsedTimeFields(&time, &fields);
    if (fields.year || fields.month || fields.day != 2 || fields.hour != 3 || fields.minute != 4 ||
        fields.second != 5 || fields.millis != 678 || fields.weekday != 55)
        ExitProcess(38);
    ExitProcess(42);
}
