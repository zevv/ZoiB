
# Metrics

Every ZoiB package can publish zero or more metrics; metrics are typically
things related to debugging: counters, addresses, durations, etc. Every metric
is a key/value pair, and metrics can be package-bound or module-bound: in the
first case, only one instance of the metric will ever exist, in the latter the
metric is available for every module instantation in a patch.

Metrics can be queried and displayed using the `zoib metrics` command.

