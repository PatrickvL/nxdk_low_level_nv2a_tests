; Word layout: v0.x is the value. A value >= 0 lands at c[96].xy + c[97].xy,
; the trial's cell; a negative value lands at c[97].xy, off screen. The colour
; is the value. c[98] is zero.
sge r0, v0.xxxx, c[98]
mov r1, c[97]
mad oPos, r0, c[96], r1
mov oDiffuse, v0.xxxx
