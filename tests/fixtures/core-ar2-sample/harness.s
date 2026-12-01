| core-ar2 0.23's ev_sample_intake site (intake.s), run in unicorn by
| tests/test_core_ar2_sample.py: the render's side of 0x40121134 (push %d5,
| %d3; jsr) and stock's intake as a stub that notes what it was passed.
        .text
        .globl  _start, SAMPLE_INTAKE
_start:
        move.l  in_starts,%d3
        move.l  in_stops,%d5
        move.l  %d5,-(%sp)
        move.l  %d3,-(%sp)
        jsr     core_sample_intake_s    | in place of jsr 0x4011c1e0
        move.l  %d3,out_d3
        move.l  %d5,out_d5
        move.l  (%sp),out_push3         | the copies the render pushes again
        move.l  4(%sp),%d0
        move.l  %d0,out_push5
        addq.l  #8,%sp
        move.l  %sp,out_sp
        .globl  done
done:   bra.s   done

SAMPLE_INTAKE:                          | stock's 0x4011c1e0 (C: keeps %d2-%d7)
        move.l  4(%sp),%d0
        move.l  %d0,seen_starts
        move.l  8(%sp),%d0
        move.l  %d0,seen_stops
        addq.l  #1,seen_calls
        rts

        .data
        .balign 4
        .globl  in_starts, in_stops, out_d3, out_d5, out_push3, out_push5, out_sp
        .globl  seen_starts, seen_stops, seen_calls, ev_sample_intake
in_starts:      .long 0
in_stops:       .long 0
out_d3:         .long 0
out_d5:         .long 0
out_push3:      .long 0
out_push5:      .long 0
out_sp:         .long 0
seen_starts:    .long 0
seen_stops:     .long 0
seen_calls:     .long 0
ev_sample_intake: .long 0, 0, 0, 0      | the event's table, filled by the test
