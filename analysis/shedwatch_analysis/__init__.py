"""Shedwatch analysis library.

Modules:
    schema       table schemas and controlled vocabularies
    io           loaders for curated tables (observed or synthetic)
    ingest       raw firmware logs -> curated tables
    validate     record-level validation
    intervals    half-open interval algebra on UTC milliseconds
    coverage     logger observation windows and feeder-level states
    schedule     schedule expansion and actual-vs-scheduled metrics
    metrics      feeder metrics, sag clustering, sag-interruption association
    calibration  least-squares fit of firmware calibration coefficients
    plotting     figure style and provenance labelling
"""

__version__ = "0.1.0"
