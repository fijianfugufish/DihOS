SAC EXAMPLES
============

Start at the main terminal prompt. Change folders once:

    files go /OS/System/Programs/Examples

Run one example at a time. Read the comments in Dite to see how it works.
For example, enter "dite fruit.sac" to open the first script.

01  Fruit deliveries
    system run fruit.sac

    Split five lines into names and quantities. The output shows apple 2,
    banana 2 and orange 1. The five deliveries total 20 units, averaging 4.
    Try changing orange 7 to orange 12. Expect 25 units, averaging 5.

02  Signal sampler
    system run signal.sac

    A sensor repeats 0 through 9. A custom pipeline stage keeps the high
    readings. The consumer takes six samples and groups them into packets.
    Expect two packets and a total of 480. Try changing "above 6" to
    "above 5". Keep the threshold below 9 so the stream can yield.

03  Weather stations
    system run forecast.sac

    Import functions from lib/weather.sac and process a list of records.
    One station sends an impossible temperature. The catch block reports
    it and the final station still prints 95 F. Change -300 to 0 and
    watch the faulty reading turn into a valid freezing temperature.

04  Two trail crews
    system run workers.sac

    Start two cooperative tasks and collect their results in reverse
    order. They climb 90 and 120 metres, for 210 metres total. Change
    strideSize before launching the first task, then change it afterwards.
    Which change affects the answer?

05  Scoreboard
    system run score.sac

    At score> type these commands one at a time:

        help
        blue 3
        gold
        show
        reset
        quit

    Blue leads by 2 before the reset. Try "gold 5" for a different result.
    The score belongs to this run. Quit returns to the original prompt.

06  Signal box
    system run lights.sac

    Click Next signal to cycle from Stop to Go to Slow and back.
    Reset always returns to Stop. Close the window to exit.
    Try changing the hex colours in gui:paint.

Ctrl+C stops a running example. Keep the lib folder beside forecast.sac.
