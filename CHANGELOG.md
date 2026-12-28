# Changelog

## [Unreleased]
- Unary plus, negation and `abs()` preserve `timedelta` fields across the full day range and report overflow for `-timedelta.max`.
- ZoneInfo offsets retain Python float results for total_seconds() and timedelta arithmetic.
- `utcnow()` and `utcfromtimestamp()` issue the Python 3.13 deprecation warnings.
- Pendulum supports date navigation, time zones, intervals, clock travel and localized date formatting in English, French and Spanish.
- Python can import dateutil and Pendulum for relative date and clock arithmetic, fixed offsets, week fields, anniversaries, timestamp offsets, boundaries and ISO dates.
- Python `ZoneInfo` reads IANA transitions and handles skipped and repeated local times in datetime conversions.
- Python calendars support week starts, date grids, day and month enums, calendar exceptions, UTC conversion and localized text and HTML output.
- Python `tzinfo` exposes its abstract methods and converts UTC using daylight saving rules. `fromutc()` validates its arguments and timezone identity.
