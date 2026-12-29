"""The folders outside the repository that the scripts of all skills use. They lie in ~/UEFILab, and an environment
variable moves one of them. No other script names them, so they can move together."""
import os

LAB = os.path.join('~', 'UEFILab')


def place(variable, *default):
    return os.path.expanduser(os.environ.get(variable, os.path.join(LAB, *default)))


def corpus():
    """The firmware images, with the snapshots of what the parser says about them"""
    return place('UEFITOOL_CORPUS', 'corpus')


def builds():
    """The builds of the harness, and the folders its checks work in"""
    return place('UEFITOOL_BUILDS', 'builds')


def fuzz():
    """Inputs, programs and findings of the fuzzing campaigns"""
    return place('UEFITOOL_FUZZ', 'fuzz')


def corpus_tools():
    """BIOSUtilities, which unpacks vendors' packages, with its Python environment"""
    return place('UEFITOOL_CORPUS_TOOLS', 'tools', 'corpus-tools')
