# Picture audit (PC)

Compares every PC picture option on exactly the same frozen race frame, so a difference is the option and nothing
else (two runs of a race never show the same frame).

1. Start an offline scripted race with `SR_AUDIT=<abs path>/configs.txt` and `SR_AUDIT_AT=5250,5700,5900,6800,7000,7200`
   (shown pictures; these six are the start line, city, grass, road, open sky and a tunnel on Metal City with the
   usual test route), a 1920x1080 window, and `sun_rays=1,speed_blur=1,pc_effects=1` in the run's settings.ini.
   Pictures land in `<run>/build/audit/`, GPU times in the log.
2. `py -3 score.py <run>`: per option and frame, the mean difference from `base` (0-255) and the brightness change.
   0.0 = the option did nothing there.
3. `py -3 chars.py <run>`: brightness and colour strength on the racers only (needs the `mask` line).
4. `py -3 sheet.py <run> <picture> out.jpg <full|x0,y0,x1,y1> <columns> <tile width> name...`: a labelled sheet to
   look at; `points.py <run> out.jpg` shows the frames themselves.

A frozen frame has no motion: check motion blur, speed lines and smoothing in a moving capture as well.
