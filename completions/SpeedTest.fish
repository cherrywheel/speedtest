# Completions for SpeedTest++

complete -c SpeedTest -f

complete -c SpeedTest -s h -l help      -d 'Show help and exit'
complete -c SpeedTest -s l -l latency   -d 'Latency test only'
complete -c SpeedTest -s q -l quality   -d 'Line quality: latency spread, jitter, packet loss'
complete -c SpeedTest -s d -l download  -d 'Download test only'
complete -c SpeedTest -s u -l upload    -d 'Upload test only'
complete -c SpeedTest -s s -l share     -d 'Print a URL to the results image'
complete -c SpeedTest -s i -l insecure  -d 'Skip SSL certificate verification'

complete -c SpeedTest -s S -l select    -d 'Pick the server interactively (default in a terminal)'
complete -c SpeedTest -s n -l no-select -d 'Skip the picker, take the lowest-ping server'
complete -c SpeedTest -s L -l list      -d 'List the nearest servers with their ping and exit'
complete -c SpeedTest -s y -l last      -d 'Show the most recent saved result, no test'
complete -c SpeedTest -s H -l history   -d 'Show the last N saved results, no test'
complete -c SpeedTest -s Y -l yandex    -d 'Test against Yandex Internetometer (for RU networks)'
complete -c SpeedTest -s F -l fast      -d 'Test against Netflix fast.com'

complete -c SpeedTest -s c -l city -x   -d 'Only servers matching this city/sponsor/host'
complete -c SpeedTest -l location -x    -d 'Use these LAT,LON coordinates instead of the IP location'
complete -c SpeedTest -s t -l test-server -x -d 'Run against a specific host:port'
complete -c SpeedTest -l quality-server   -x -d 'Line quality test against a specific host:port'
complete -c SpeedTest -s o -l output -x -a 'verbose\t"Human readable (default)" text\t"KEY=value lines" json\t"Single JSON object"' -d 'Output type'
