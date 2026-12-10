extern "C" void walk_with_cleanup(void *, void *);
extern "C" void record_destruction(void);

extern "C" void walk_with_destructor(void *frame, void *target)
{
    struct guard {
        ~guard() { record_destruction(); }
    } local;
    walk_with_cleanup(frame, target);
}
